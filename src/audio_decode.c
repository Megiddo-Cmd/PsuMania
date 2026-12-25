#include "psum_api.h"

#include <pspkernel.h>
#include <stdlib.h>
#include <string.h>

#if defined(__has_include)
#  if __has_include("minimp3.h")
#    define PSUM_ENABLE_MINIMP3 1
#    define MINIMP3_ONLY_MP3
#    define MINIMP3_NO_SIMD
#    define MINIMP3_IMPLEMENTATION
#    include "minimp3.h"
#  endif
#  if __has_include("stb_vorbis.c")
#    define PSUM_ENABLE_STB_VORBIS 1
#    define STB_VORBIS_NO_STDIO
#    define STB_VORBIS_NO_PUSHDATA_API
#    include "stb_vorbis.c"
#  endif
#endif

static void write_resampled_stereo_chunk(SceUID out_fd,
                                         const int16_t *src,
                                         int src_frames,
                                         int channels,
                                         int src_rate,
                                         double *phase_acc) {
    if (src_frames <= 0 || channels <= 0 || src_rate <= 0) return;

    int16_t out_buf[512 * 2];
    int out_i = 0;

    double step = (double)src_rate / (double)PSUM_AUDIO_RATE;
    double pos  = *phase_acc;

    while (pos < (double)src_frames) {
        int idx = (int)pos;
        if (idx >= src_frames) idx = src_frames - 1;

        int16_t l = src[idx * channels];
        int16_t r = (channels >= 2) ? src[idx * channels + 1] : l;

        out_buf[out_i * 2]     = l;
        out_buf[out_i * 2 + 1] = r;
        out_i++;

        if (out_i == 512) {
            sceIoWrite(out_fd, out_buf, (int)(out_i * 4));
            out_i = 0;
        }
        pos += step;
    }

    if (out_i > 0) {
        sceIoWrite(out_fd, out_buf, (int)(out_i * 4));
    }
    *phase_acc = pos - (double)src_frames;
}

int audio_decode_mp3_to_pcm(const uint8_t *mp3_data, size_t mp3_size,
                            const char *out_pcm_path) {
#if defined(PSUM_ENABLE_MINIMP3)
    if (!mp3_data || mp3_size == 0 || !out_pcm_path) return -1;

    SceUID out_fd = sceIoOpen(out_pcm_path,
                              PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (out_fd < 0) return -1;

    mp3dec_t dec;
    mp3dec_init(&dec);

    mp3d_sample_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    mp3dec_frame_info_t info;
    size_t offset = 0;
    double phase_acc = 0.0;
    int decoded_any = 0;

    while (offset < mp3_size) {
        int remaining = (int)(mp3_size - offset);
        int samples = mp3dec_decode_frame(&dec, mp3_data + offset,
                                          remaining, pcm, &info);
        if (info.frame_bytes == 0) {
            break;
        }
        offset += (size_t)info.frame_bytes;

        if (samples > 0 && info.channels > 0 && info.hz > 0) {
            decoded_any = 1;
            write_resampled_stereo_chunk(out_fd, pcm, samples,
                                         info.channels, info.hz, &phase_acc);
        }
    }

    sceIoClose(out_fd);
    return decoded_any ? 0 : -2;
#else
    (void)mp3_data;
    (void)mp3_size;
    (void)out_pcm_path;
    return -100; /* minimp3.h not present in third_party/ */
#endif
}

int audio_decode_ogg_to_pcm(const uint8_t *ogg_data, size_t ogg_size,
                            const char *out_pcm_path) {
#if defined(PSUM_ENABLE_STB_VORBIS)
    if (!ogg_data || ogg_size == 0 || !out_pcm_path) return -1;

    int err = 0;
    stb_vorbis *v = stb_vorbis_open_memory(ogg_data, (int)ogg_size, &err, NULL);
    if (!v) return -1;

    stb_vorbis_info info = stb_vorbis_get_info(v);
    if (info.channels <= 0 || info.sample_rate == 0) {
        stb_vorbis_close(v);
        return -2;
    }

    SceUID out_fd = sceIoOpen(out_pcm_path,
                              PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (out_fd < 0) {
        stb_vorbis_close(v);
        return -1;
    }

    int16_t pcm[1024 * 2];
    double phase_acc = 0.0;
    int decoded_any = 0;

    for (;;) {
        int frames = stb_vorbis_get_samples_short_interleaved(
            v, info.channels, pcm, 1024 * info.channels);
        if (frames <= 0) break;
        decoded_any = 1;
        write_resampled_stereo_chunk(out_fd, pcm, frames,
                                     info.channels, (int)info.sample_rate,
                                     &phase_acc);
    }

    sceIoClose(out_fd);
    stb_vorbis_close(v);
    return decoded_any ? 0 : -2;
#else
    (void)ogg_data;
    (void)ogg_size;
    (void)out_pcm_path;
    return -100; /* stb_vorbis.c not present in third_party/ */
#endif
}
