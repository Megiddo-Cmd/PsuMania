#include "psum_api.h"

#include <pspkernel.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ============================================================
 * Minimal Pure-C Deflate (RFC 1951) Inflate Implementation
 * Supports stored (0), fixed Huffman (1), dynamic Huffman (2)
 * ============================================================ */
typedef struct {
    const uint8_t *src;
    size_t         src_len;
    size_t         src_pos;
    uint32_t       bit_buf;
    int            bit_cnt;

    uint8_t       *dst;
    size_t         dst_cap;
    size_t         dst_pos;
} InflateState;

typedef struct {
    uint16_t counts[16];
    uint16_t symbols[288];
} HuffTable;

static uint32_t inf_bits(InflateState *s, int n) {
    while (s->bit_cnt < n) {
        uint8_t b = (s->src_pos < s->src_len) ? s->src[s->src_pos++] : 0;
        s->bit_buf |= ((uint32_t)b) << s->bit_cnt;
        s->bit_cnt += 8;
    }
    uint32_t val = s->bit_buf & ((1u << n) - 1u);
    s->bit_buf >>= n;
    s->bit_cnt -= n;
    return val;
}

static void huff_build(HuffTable *h, const uint8_t *lens, int num) {
    memset(h->counts, 0, sizeof(h->counts));
    for (int i = 0; i < num; i++) {
        if (lens[i] < 16) h->counts[lens[i]]++;
    }
    h->counts[0] = 0;
    uint16_t offs[16];
    offs[0] = 0;
    offs[1] = 0;
    for (int i = 1; i < 15; i++) {
        offs[i + 1] = (uint16_t)(offs[i] + h->counts[i]);
    }
    for (int i = 0; i < num; i++) {
        if (lens[i] != 0 && lens[i] < 16) {
            h->symbols[offs[lens[i]]++] = (uint16_t)i;
        }
    }
}

static int huff_decode(InflateState *s, const HuffTable *h) {
    int code = 0;
    int first = 0;
    int index = 0;
    for (int len = 1; len <= 15; len++) {
        code |= (int)inf_bits(s, 1);
        int count = h->counts[len];
        if (code - count < first) {
            return h->symbols[index + (code - first)];
        }
        index += count;
        first += count;
        first <<= 1;
        code  <<= 1;
    }
    return -1;
}

static int inf_codes(InflateState *s, const HuffTable *litlen, const HuffTable *dist) {
    static const uint16_t len_base[29] = {
        3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,
        131,163,195,227,258
    };
    static const uint8_t len_ext[29] = {
        0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0
    };
    static const uint16_t dst_base[30] = {
        1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,
        2049,3073,4097,6145,8193,12289,16385,24577
    };
    static const uint8_t dst_ext[30] = {
        0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13
    };

    for (;;) {
        int sym = huff_decode(s, litlen);
        if (sym < 0) return -1;
        if (sym < 256) {
            if (s->dst_pos >= s->dst_cap) return -2;
            s->dst[s->dst_pos++] = (uint8_t)sym;
        } else if (sym == 256) {
            return 0;
        } else {
            sym -= 257;
            if (sym >= 29) return -1;
            uint32_t length = len_base[sym] + inf_bits(s, len_ext[sym]);
            int dsym = huff_decode(s, dist);
            if (dsym < 0 || dsym >= 30) return -1;
            uint32_t distance = dst_base[dsym] + inf_bits(s, dst_ext[dsym]);
            if (distance > s->dst_pos || s->dst_pos + length > s->dst_cap) {
                return -2;
            }
            for (uint32_t i = 0; i < length; i++) {
                s->dst[s->dst_pos] = s->dst[s->dst_pos - distance];
                s->dst_pos++;
            }
        }
    }
}

static int deflate_inflate(const uint8_t *src, size_t src_len,
                           uint8_t *dst, size_t dst_cap, size_t *out_len) {
    InflateState s;
    memset(&s, 0, sizeof(s));
    s.src     = src;
    s.src_len = src_len;
    s.dst     = dst;
    s.dst_cap = dst_cap;

    int bfinal = 0;
    while (!bfinal) {
        bfinal = (int)inf_bits(&s, 1);
        int btype = (int)inf_bits(&s, 2);

        if (btype == 0) {
            s.bit_buf = 0;
            s.bit_cnt = 0;
            if (s.src_pos + 4 > s.src_len) return -1;
            uint16_t len  = (uint16_t)(s.src[s.src_pos] | (s.src[s.src_pos + 1] << 8));
            uint16_t nlen = (uint16_t)(s.src[s.src_pos + 2] | (s.src[s.src_pos + 3] << 8));
            s.src_pos += 4;
            if ((uint16_t)(~len) != nlen) return -1;
            if (s.src_pos + len > s.src_len || s.dst_pos + len > s.dst_cap) return -2;
            memcpy(s.dst + s.dst_pos, s.src + s.src_pos, len);
            s.src_pos += len;
            s.dst_pos += len;
        } else if (btype == 1) {
            uint8_t lens[288];
            for (int i = 0; i <= 143; i++) lens[i] = 8;
            for (int i = 144; i <= 255; i++) lens[i] = 9;
            for (int i = 256; i <= 279; i++) lens[i] = 7;
            for (int i = 280; i <= 287; i++) lens[i] = 8;
            HuffTable litlen, dist;
            huff_build(&litlen, lens, 288);
            uint8_t dlens[32];
            for (int i = 0; i < 32; i++) dlens[i] = 5;
            huff_build(&dist, dlens, 32);
            if (inf_codes(&s, &litlen, &dist) != 0) return -1;
        } else if (btype == 2) {
            static const uint8_t cl_order[19] = {
                16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
            };
            int hlit  = (int)inf_bits(&s, 5) + 257;
            int hdist = (int)inf_bits(&s, 5) + 1;
            int hclen = (int)inf_bits(&s, 4) + 4;
            if (hlit > 286 || hdist > 30) return -1;

            uint8_t cl_lens[19];
            memset(cl_lens, 0, sizeof(cl_lens));
            for (int i = 0; i < hclen; i++) {
                cl_lens[cl_order[i]] = (uint8_t)inf_bits(&s, 3);
            }
            HuffTable cl_tab;
            huff_build(&cl_tab, cl_lens, 19);

            uint8_t lens[320];
            memset(lens, 0, sizeof(lens));
            int total = hlit + hdist;
            int idx = 0;
            while (idx < total) {
                int sym = huff_decode(&s, &cl_tab);
                if (sym < 0) return -1;
                if (sym < 16) {
                    lens[idx++] = (uint8_t)sym;
                } else {
                    int rep = 0;
                    uint8_t val = 0;
                    if (sym == 16) {
                        if (idx == 0) return -1;
                        val = lens[idx - 1];
                        rep = 3 + (int)inf_bits(&s, 2);
                    } else if (sym == 17) {
                        rep = 3 + (int)inf_bits(&s, 3);
                    } else {
                        rep = 11 + (int)inf_bits(&s, 7);
                    }
                    if (idx + rep > total) return -1;
                    while (rep-- > 0) lens[idx++] = val;
                }
            }
            HuffTable litlen, dist;
            huff_build(&litlen, lens, hlit);
            huff_build(&dist, lens + hlit, hdist);
            if (inf_codes(&s, &litlen, &dist) != 0) return -1;
        } else {
            return -1;
        }
    }

    if (out_len) *out_len = s.dst_pos;
    return 0;
}

/* ============================================================
 * Little-endian ZIP Helpers
 * ============================================================ */
static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)(p[0] | (p[1] << 8));
}
static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int has_ext_ci(const char *name, const char *ext) {
    size_t nl = strlen(name);
    size_t el = strlen(ext);
    if (nl < el) return 0;
    return strcasecmp(name + nl - el, ext) == 0;
}

static int file_exists(const char *path) {
    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd >= 0) {
        sceIoClose(fd);
        return 1;
    }
    return 0;
}

/* Locate EOCD and extract entry matching target_name (or first .osu if target_name == NULL) */
static int zip_find_and_extract(const char *zip_path, const char *target_name,
                                int find_osu, char *found_name, size_t found_sz,
                                uint8_t **out_buf, size_t *out_size) {
    SceUID fd = sceIoOpen(zip_path, PSP_O_RDONLY, 0);
    if (fd < 0) return -1;

    SceOff fsize = sceIoLseek(fd, 0, PSP_SEEK_END);
    if (fsize < 22) {
        sceIoClose(fd);
        return -1;
    }

    uint32_t tail_len = (fsize > 65557) ? 65557u : (uint32_t)fsize;
    uint8_t *tail = (uint8_t *)malloc(tail_len);
    if (!tail) {
        sceIoClose(fd);
        return -1;
    }

    sceIoLseek(fd, fsize - (SceOff)tail_len, PSP_SEEK_SET);
    sceIoRead(fd, tail, tail_len);

    int32_t eocd_off = -1;
    for (int32_t i = (int32_t)tail_len - 22; i >= 0; i--) {
        if (rd32(tail + i) == 0x06054b50u) {
            eocd_off = i;
            break;
        }
    }
    if (eocd_off < 0) {
        free(tail);
        sceIoClose(fd);
        return -1;
    }

    uint16_t entry_count = rd16(tail + eocd_off + 10);
    uint32_t cd_size     = rd32(tail + eocd_off + 12);
    uint32_t cd_offset   = rd32(tail + eocd_off + 16);
    free(tail);

    uint8_t *cd = (uint8_t *)malloc(cd_size);
    if (!cd) {
        sceIoClose(fd);
        return -1;
    }
    sceIoLseek(fd, (SceOff)cd_offset, PSP_SEEK_SET);
    if (sceIoRead(fd, cd, cd_size) != (int)cd_size) {
        free(cd);
        sceIoClose(fd);
        return -1;
    }

    uint32_t pos = 0;
    int matched = 0;
    uint16_t method = 0;
    uint32_t comp_size = 0, uncomp_size = 0, lfh_off = 0;
    char ename[256];

    for (uint16_t i = 0; i < entry_count && pos + 46 <= cd_size; i++) {
        if (rd32(cd + pos) != 0x02014b50u) break;
        method      = rd16(cd + pos + 10);
        comp_size   = rd32(cd + pos + 20);
        uncomp_size = rd32(cd + pos + 24);
        uint16_t fn_len = rd16(cd + pos + 28);
        uint16_t ex_len = rd16(cd + pos + 30);
        uint16_t cm_len = rd16(cd + pos + 32);
        lfh_off     = rd32(cd + pos + 42);

        size_t copy_len = (fn_len < sizeof(ename) - 1) ? fn_len : sizeof(ename) - 1;
        memcpy(ename, cd + pos + 46, copy_len);
        ename[copy_len] = '\0';

        pos += 46 + fn_len + ex_len + cm_len;

        if (find_osu) {
            if (has_ext_ci(ename, ".osu")) {
                matched = 1;
                break;
            }
        } else if (target_name && strcasecmp(ename, target_name) == 0) {
            matched = 1;
            break;
        }
    }
    free(cd);

    if (!matched) {
        sceIoClose(fd);
        return -2;
    }

    if (found_name && found_sz > 0) {
        strncpy(found_name, ename, found_sz - 1);
        found_name[found_sz - 1] = '\0';
    }

    uint8_t lfh[30];
    sceIoLseek(fd, (SceOff)lfh_off, PSP_SEEK_SET);
    if (sceIoRead(fd, lfh, sizeof(lfh)) != (int)sizeof(lfh) ||
        rd32(lfh) != 0x04034b50u) {
        sceIoClose(fd);
        return -1;
    }
    uint16_t l_fn = rd16(lfh + 26);
    uint16_t l_ex = rd16(lfh + 28);
    sceIoLseek(fd, (SceOff)(lfh_off + 30 + l_fn + l_ex), PSP_SEEK_SET);

    uint8_t *comp = (uint8_t *)malloc(comp_size ? comp_size : 1);
    if (!comp) {
        sceIoClose(fd);
        return -1;
    }
    if (comp_size > 0 && sceIoRead(fd, comp, comp_size) != (int)comp_size) {
        free(comp);
        sceIoClose(fd);
        return -1;
    }
    sceIoClose(fd);

    if (method == 0) {
        *out_buf  = comp;
        *out_size = comp_size;
        return 0;
    } else if (method == 8) {
        uint8_t *uncomp = (uint8_t *)malloc(uncomp_size + 1);
        if (!uncomp) {
            free(comp);
            return -1;
        }
        size_t actual = 0;
        int r = deflate_inflate(comp, comp_size, uncomp, uncomp_size, &actual);
        free(comp);
        if (r != 0) {
            free(uncomp);
            return -1;
        }
        uncomp[actual] = '\0';
        *out_buf  = uncomp;
        *out_size = actual;
        return 0;
    }

    free(comp);
    return -3; /* unsupported compression method */
}

int fs_osz_extract_entry(const char *zip_path, const char *entry_name,
                         uint8_t **out_buf, size_t *out_size) {
    return zip_find_and_extract(zip_path, entry_name, 0, NULL, 0, out_buf, out_size);
}

int fs_osz_convert_wav_to_pcm(const char *wav_data, size_t wav_size,
                              const char *out_pcm_path) {
    if (!wav_data || wav_size < 44 || !out_pcm_path) return -1;
    const uint8_t *w = (const uint8_t *)wav_data;
    if (memcmp(w, "RIFF", 4) != 0 || memcmp(w + 8, "WAVE", 4) != 0) {
        return -1;
    }

    uint16_t audio_fmt = 0, channels = 0, bits = 0;
    uint32_t sample_rate = 0, data_off = 0, data_size = 0;

    size_t pos = 12;
    while (pos + 8 <= wav_size) {
        uint32_t cid  = rd32(w + pos);
        uint32_t csz  = rd32(w + pos + 4);
        pos += 8;
        if (pos + csz > wav_size) break;

        if (cid == 0x20746d66u && csz >= 16) { /* "fmt " */
            audio_fmt   = rd16(w + pos);
            channels    = rd16(w + pos + 2);
            sample_rate = rd32(w + pos + 4);
            bits        = rd16(w + pos + 14);
        } else if (cid == 0x61746164u) { /* "data" */
            data_off  = (uint32_t)pos;
            data_size = csz;
            break;
        }
        pos += csz + (csz & 1u);
    }

    if (audio_fmt != 1 || bits != 16 || channels < 1 || channels > 2 ||
        sample_rate == 0 || data_size == 0) {
        return -2;
    }

    SceUID out_fd = sceIoOpen(out_pcm_path,
                              PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (out_fd < 0) return -1;

    uint32_t in_frames = data_size / (channels * 2u);
    uint32_t out_frames = (uint32_t)(((uint64_t)in_frames * PSUM_AUDIO_RATE) / sample_rate);
    const int16_t *samples = (const int16_t *)(w + data_off);

    int16_t chunk[512 * 2];
    uint32_t ci = 0;
    for (uint32_t i = 0; i < out_frames; i++) {
        uint32_t src_i = (uint32_t)(((uint64_t)i * sample_rate) / PSUM_AUDIO_RATE);
        if (src_i >= in_frames) src_i = in_frames - 1;
        int16_t l = samples[src_i * channels];
        int16_t r = (channels == 2) ? samples[src_i * channels + 1] : l;
        chunk[ci * 2]     = l;
        chunk[ci * 2 + 1] = r;
        ci++;
        if (ci == 512) {
            sceIoWrite(out_fd, chunk, sizeof(chunk));
            ci = 0;
        }
    }
    if (ci > 0) {
        sceIoWrite(out_fd, chunk, (int)(ci * 4u));
    }

    sceIoClose(out_fd);
    return 0;
}

int fs_osz_scan_songs(SongMeta *out_songs, int max_songs) {
    if (!out_songs || max_songs <= 0) return 0;

    cache_ensure_dir(PSUM_BASE_DIR);
    cache_ensure_dir(PSUM_SONGS_DIR);
    cache_ensure_dir(PSUM_CACHE_DIR);

    SceUID dfd = sceIoDopen(PSUM_SONGS_DIR);
    if (dfd < 0) return 0;

    int count = 0;
    SceIoDirent dir;
    memset(&dir, 0, sizeof(dir));

    while (count < max_songs && sceIoDread(dfd, &dir) > 0) {
        if (dir.d_name[0] == '.') continue;
        if (!has_ext_ci(dir.d_name, ".osz")) continue;

        SongMeta *m = &out_songs[count];
        memset(m, 0, sizeof(*m));
        strncpy(m->title, dir.d_name, sizeof(m->title) - 1);
        strncpy(m->artist, "OSZ Archive", sizeof(m->artist) - 1);
        snprintf(m->source_path, sizeof(m->source_path),
                 "%s/%s", PSUM_SONGS_DIR, dir.d_name);
        cache_make_song_dir(dir.d_name, m->cache_dir, sizeof(m->cache_dir));

        char chart_path[PSUM_MAX_PATH];
        char pcm_path[PSUM_MAX_PATH];
        snprintf(chart_path, sizeof(chart_path), "%s/chart.bin", m->cache_dir);
        snprintf(pcm_path,   sizeof(pcm_path),   "%s/audio.pcm", m->cache_dir);
        m->has_chart_cache = (uint8_t)file_exists(chart_path);
        m->has_audio_cache = (uint8_t)file_exists(pcm_path);

        count++;
        memset(&dir, 0, sizeof(dir));
    }

    sceIoDclose(dfd);
    return count;
}

int fs_osz_load_or_build(SongMeta *meta, ChartData *chart,
                         int promote_4k_stick) {
    if (!meta || !chart) return -1;

    cache_ensure_dir(meta->cache_dir);

    char chart_path[PSUM_MAX_PATH];
    char pcm_path[PSUM_MAX_PATH];
    snprintf(chart_path, sizeof(chart_path), "%s/chart.bin", meta->cache_dir);
    snprintf(pcm_path,   sizeof(pcm_path),   "%s/audio.pcm", meta->cache_dir);

    if (cache_load_chart(chart_path, chart) == 0) {
        meta->has_chart_cache = 1;
        meta->has_audio_cache = (uint8_t)file_exists(pcm_path);
        chart->meta = *meta;
        return 0;
    }

    uint8_t *osu_buf = NULL;
    size_t   osu_sz  = 0;
    char     osu_name[256];
    if (zip_find_and_extract(meta->source_path, NULL, 1,
                             osu_name, sizeof(osu_name),
                             &osu_buf, &osu_sz) != 0) {
        return -1;
    }

    int parsed = osu_parse_buffer((const char *)osu_buf, osu_sz,
                                  chart, promote_4k_stick);
    free(osu_buf);
    if (parsed < 0) return -2;

    if (chart->meta.title[0]) {
        strncpy(meta->title, chart->meta.title, sizeof(meta->title) - 1);
    }
    if (chart->meta.artist[0]) {
        strncpy(meta->artist, chart->meta.artist, sizeof(meta->artist) - 1);
    }
    if (chart->meta.version[0]) {
        strncpy(meta->version, chart->meta.version, sizeof(meta->version) - 1);
    }
    if (chart->meta.audio_filename[0]) {
        strncpy(meta->audio_filename, chart->meta.audio_filename,
                sizeof(meta->audio_filename) - 1);
    }
    chart->meta = *meta;

    if (cache_save_chart(chart_path, chart) == 0) {
        meta->has_chart_cache = 1;
    }

    /* Extract audio file if listed; decode WAV/MP3/OGG directly to audio.pcm */
    if (!file_exists(pcm_path) && meta->audio_filename[0]) {
        uint8_t *aud_buf = NULL;
        size_t   aud_sz  = 0;
        if (fs_osz_extract_entry(meta->source_path, meta->audio_filename,
                                 &aud_buf, &aud_sz) == 0) {
            int decoded = -100;
            if (has_ext_ci(meta->audio_filename, ".wav")) {
                decoded = fs_osz_convert_wav_to_pcm((const char *)aud_buf, aud_sz,
                                                    pcm_path);
            } else if (has_ext_ci(meta->audio_filename, ".mp3")) {
                decoded = audio_decode_mp3_to_pcm(aud_buf, aud_sz, pcm_path);
            } else if (has_ext_ci(meta->audio_filename, ".ogg")) {
                decoded = audio_decode_ogg_to_pcm(aud_buf, aud_sz, pcm_path);
            }

            if (decoded == 0) {
                meta->has_audio_cache = 1;
            } else {
                /* Decoder header not bundled yet or failed: keep raw audio in cache */
                char raw_path[PSUM_MAX_PATH];
                snprintf(raw_path, sizeof(raw_path), "%s/%s",
                         meta->cache_dir, meta->audio_filename);
                SceUID afd = sceIoOpen(raw_path,
                                       PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC,
                                       0777);
                if (afd >= 0) {
                    sceIoWrite(afd, aud_buf, (int)aud_sz);
                    sceIoClose(afd);
                }
            }
            free(aud_buf);
        }
    }

    return 0;
}
