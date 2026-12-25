#include "psum_api.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

typedef enum {
    SEC_NONE = 0,
    SEC_GENERAL,
    SEC_METADATA,
    SEC_DIFFICULTY,
    SEC_HITOBJECTS
} OsuSection;

static void trim_inplace(char *s) {
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\r' || s[len - 1] == '\n' ||
                       s[len - 1] == ' '  || s[len - 1] == '\t')) {
        s[--len] = '\0';
    }
    char *start = s;
    while (*start == ' ' || *start == '\t') start++;
    if (start != s) memmove(s, start, strlen(start) + 1);
}

static int parse_kv(const char *line, char *key, size_t key_sz,
                    char *val, size_t val_sz) {
    const char *colon = strchr(line, ':');
    if (!colon) return 0;

    size_t klen = (size_t)(colon - line);
    if (klen >= key_sz) klen = key_sz - 1;
    memcpy(key, line, klen);
    key[klen] = '\0';
    trim_inplace(key);

    strncpy(val, colon + 1, val_sz - 1);
    val[val_sz - 1] = '\0';
    trim_inplace(val);
    return 1;
}

static int note_cmp(const void *a, const void *b) {
    const RuntimeNote *na = (const RuntimeNote *)a;
    const RuntimeNote *nb = (const RuntimeNote *)b;
    if (na->time_ms < nb->time_ms) return -1;
    if (na->time_ms > nb->time_ms) return  1;
    if (na->lane < nb->lane)       return -1;
    if (na->lane > nb->lane)       return  1;
    return 0;
}

void osu_sort_notes(RuntimeNote *notes, uint32_t count) {
    if (notes && count > 1) {
        qsort(notes, count, sizeof(RuntimeNote), note_cmp);
    }
}

static uint8_t map_lane_to_5b(int x, uint8_t cols) {
    if (cols == 0) cols = 4;
    int raw = (x * (int)cols) / 512;
    if (raw < 0) raw = 0;
    if (raw >= (int)cols) raw = (int)cols - 1;

    if (cols == 5) {
        return (uint8_t)raw; /* lane 2 = stick */
    } else if (cols == 6) {
        /* 0->0, 1->1, 2->2, 3->2, 4->3, 5->4 */
        static const uint8_t map6[6] = { 0, 1, 2, 2, 3, 4 };
        return map6[raw];
    } else if (cols == 4) {
        /* 0->0, 1->1, 2->3, 3->4 (keep outer pairs, lane 2 free for stick promotion) */
        static const uint8_t map4[4] = { 0, 1, 3, 4 };
        return map4[raw];
    }
    return (uint8_t)((raw * MODE_5B) / cols);
}

int osu_parse_buffer(const char *buf, size_t len, ChartData *chart,
                     int promote_4k_stick) {
    if (!buf || len == 0 || !chart || !chart->notes || chart->capacity == 0) {
        return -1;
    }

    OsuSection sec = SEC_NONE;
    int     mode = -1;
    uint8_t cols = 4;
    uint32_t count = 0;
    uint32_t end_ms = 0;

    char line[512];
    size_t pos = 0;

    chart->meta.title[0] = '\0';
    chart->meta.artist[0] = '\0';
    chart->meta.version[0] = '\0';
    chart->meta.audio_filename[0] = '\0';
    chart->meta.circle_size = 4;

    while (pos < len) {
        size_t li = 0;
        while (pos < len && buf[pos] != '\n' && li + 1 < sizeof(line)) {
            line[li++] = buf[pos++];
        }
        while (pos < len && buf[pos] != '\n') pos++;
        if (pos < len && buf[pos] == '\n') pos++;
        line[li] = '\0';
        trim_inplace(line);

        if (line[0] == '\0' || (line[0] == '/' && line[1] == '/')) {
            continue;
        }

        if (line[0] == '[') {
            if (strcmp(line, "[General]") == 0)         sec = SEC_GENERAL;
            else if (strcmp(line, "[Metadata]") == 0)   sec = SEC_METADATA;
            else if (strcmp(line, "[Difficulty]") == 0) sec = SEC_DIFFICULTY;
            else if (strcmp(line, "[HitObjects]") == 0) sec = SEC_HITOBJECTS;
            else                                        sec = SEC_NONE;
            continue;
        }

        char key[64], val[256];
        if (sec == SEC_GENERAL) {
            if (parse_kv(line, key, sizeof(key), val, sizeof(val))) {
                if (strcmp(key, "Mode") == 0) {
                    mode = atoi(val);
                } else if (strcmp(key, "AudioFilename") == 0) {
                    strncpy(chart->meta.audio_filename, val,
                            sizeof(chart->meta.audio_filename) - 1);
                }
            }
        } else if (sec == SEC_METADATA) {
            if (parse_kv(line, key, sizeof(key), val, sizeof(val))) {
                if (strcmp(key, "Title") == 0) {
                    strncpy(chart->meta.title, val, sizeof(chart->meta.title) - 1);
                } else if (strcmp(key, "Artist") == 0) {
                    strncpy(chart->meta.artist, val, sizeof(chart->meta.artist) - 1);
                } else if (strcmp(key, "Version") == 0) {
                    strncpy(chart->meta.version, val, sizeof(chart->meta.version) - 1);
                }
            }
        } else if (sec == SEC_DIFFICULTY) {
            if (parse_kv(line, key, sizeof(key), val, sizeof(val))) {
                if (strcmp(key, "CircleSize") == 0) {
                    int cs = atoi(val);
                    if (cs < 1) cs = 4;
                    if (cs > 18) cs = 6;
                    cols = (uint8_t)cs;
                    chart->meta.circle_size = cols;
                }
            }
        } else if (sec == SEC_HITOBJECTS) {
            if (mode != -1 && mode != 3) {
                continue; /* Filter non-mania modes */
            }
            if (count >= chart->capacity) {
                continue;
            }

            /* Format: x,y,time,type,hitSound,endTime:hitSample */
            char *p = line;
            int x = (int)strtol(p, &p, 10);
            if (*p != ',') continue;
            p++;
            (void)strtol(p, &p, 10); /* y */
            if (*p != ',') continue;
            p++;
            uint32_t t_ms = (uint32_t)strtoul(p, &p, 10);
            if (*p != ',') continue;
            p++;
            uint32_t htype = (uint32_t)strtoul(p, &p, 10);
            if (*p != ',') continue;
            p++;
            (void)strtoul(p, &p, 10); /* hitSound */

            uint32_t duration_ms = 0u;
            if ((htype & 128u) != 0u && *p == ',') {
                p++;
                uint32_t end_t = (uint32_t)strtoul(p, &p, 10);
                if (end_t > t_ms) {
                    duration_ms = end_t - t_ms;
                }
            }

            uint8_t lane = map_lane_to_5b(x, cols);
            NoteType nt = NOTE_TAP;
            if (lane == PSUM_STICK_LANE) {
                nt = NOTE_STICK;
            } else if (duration_ms > 0u) {
                nt = NOTE_HOLD;
            }

            RuntimeNote *rn = &chart->notes[count++];
            rn->time_ms        = t_ms;
            rn->duration_ms    = duration_ms;
            rn->lane           = lane;
            rn->type           = (uint8_t)nt;
            rn->state          = NOTE_STATE_PENDING;
            rn->head_hit       = 0;
            rn->judge_delta_ms = 0;

            uint32_t t_end = t_ms + duration_ms;
            if (t_end > end_ms) end_ms = t_end;
        }
    }

    if (mode != 3 && count == 0) {
        return -2; /* Not an osu!mania chart */
    }

    osu_sort_notes(chart->notes, count);

    /* Optional 4K high-density promotion: convert dense single taps to lane 2 stick notes */
    if (promote_4k_stick && cols == 4 && count > 2) {
        uint32_t streak = 0;
        for (uint32_t i = 1; i < count; i++) {
            uint32_t dt = chart->notes[i].time_ms - chart->notes[i - 1].time_ms;
            if (dt > 0 && dt <= 180u && chart->notes[i].duration_ms == 0u) {
                streak++;
                if (streak >= 4u) {
                    chart->notes[i].lane = PSUM_STICK_LANE;
                    chart->notes[i].type = NOTE_STICK;
                    streak = 0;
                }
            } else {
                streak = 0;
            }
        }
    }

    chart->header.magic      = PSUM_MAGIC;
    chart->header.version    = PSUM_VERSION;
    chart->header.lane_count = MODE_5B;
    chart->header.reserved   = 0;
    chart->header.note_count = count;
    chart->header.offset_ms  = chart->meta.offset_ms;
    chart->note_count        = count;
    chart->end_time_ms       = end_ms;

    return (int)count;
}
