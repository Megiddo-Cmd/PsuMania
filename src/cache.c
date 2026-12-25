#include "psum_api.h"

#include <pspkernel.h>
#include <stdio.h>
#include <string.h>

int cache_ensure_dir(const char *path) {
    if (!path || !path[0]) return -1;
    SceUID dfd = sceIoDopen(path);
    if (dfd >= 0) {
        sceIoDclose(dfd);
        return 0;
    }
    return sceIoMkdir(path, 0777);
}

void cache_make_song_dir(const char *osz_name, char *out_dir, size_t out_size) {
    if (!out_dir || out_size == 0) return;

    char slug[96];
    size_t si = 0;
    for (size_t i = 0; osz_name && osz_name[i] && si + 1 < sizeof(slug); i++) {
        char c = osz_name[i];
        if (c == '.' && (osz_name[i + 1] == 'o' || osz_name[i + 1] == 'O')) {
            break;
        }
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_') {
            slug[si++] = c;
        } else {
            slug[si++] = '_';
        }
    }
    if (si == 0) {
        strcpy(slug, "song");
    } else {
        slug[si] = '\0';
    }

    snprintf(out_dir, out_size, "%s/%s", PSUM_CACHE_DIR, slug);
}

int cache_save_chart(const char *chart_path, const ChartData *chart) {
    if (!chart_path || !chart || !chart->notes) return -1;

    SceUID fd = sceIoOpen(chart_path,
                          PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd < 0) return -1;

    ChartHeader hdr;
    hdr.magic      = PSUM_MAGIC;
    hdr.version    = PSUM_VERSION;
    hdr.lane_count = chart->header.lane_count ? chart->header.lane_count : MODE_5B;
    hdr.reserved   = 0;
    hdr.note_count = chart->note_count;
    hdr.offset_ms  = chart->header.offset_ms;

    if (sceIoWrite(fd, &hdr, sizeof(hdr)) != (int)sizeof(hdr)) {
        sceIoClose(fd);
        return -1;
    }

    for (uint32_t i = 0; i < chart->note_count; i++) {
        ChartNoteDisk dn;
        dn.time_ms     = chart->notes[i].time_ms;
        dn.duration_ms = chart->notes[i].duration_ms;
        dn.lane        = chart->notes[i].lane;
        dn.type        = chart->notes[i].type;
        dn.flags       = 0;

        if (sceIoWrite(fd, &dn, sizeof(dn)) != (int)sizeof(dn)) {
            sceIoClose(fd);
            return -1;
        }
    }

    sceIoClose(fd);
    return 0;
}

int cache_load_chart(const char *chart_path, ChartData *chart) {
    if (!chart_path || !chart || !chart->notes || chart->capacity == 0) {
        return -1;
    }

    SceUID fd = sceIoOpen(chart_path, PSP_O_RDONLY, 0);
    if (fd < 0) return -1;

    ChartHeader hdr;
    if (sceIoRead(fd, &hdr, sizeof(hdr)) != (int)sizeof(hdr)) {
        sceIoClose(fd);
        return -1;
    }

    if (hdr.magic != PSUM_MAGIC || hdr.version != PSUM_VERSION ||
        hdr.note_count > chart->capacity) {
        sceIoClose(fd);
        return -1;
    }

    uint32_t end_ms = 0;
    for (uint32_t i = 0; i < hdr.note_count; i++) {
        ChartNoteDisk dn;
        if (sceIoRead(fd, &dn, sizeof(dn)) != (int)sizeof(dn)) {
            sceIoClose(fd);
            return -1;
        }
        RuntimeNote *rn = &chart->notes[i];
        rn->time_ms        = dn.time_ms;
        rn->duration_ms    = dn.duration_ms;
        rn->lane           = dn.lane;
        rn->type           = dn.type;
        rn->state          = NOTE_STATE_PENDING;
        rn->head_hit       = 0;
        rn->judge_delta_ms = 0;

        uint32_t t_end = dn.time_ms + dn.duration_ms;
        if (t_end > end_ms) end_ms = t_end;
    }

    sceIoClose(fd);

    chart->header      = hdr;
    chart->note_count  = hdr.note_count;
    chart->end_time_ms = end_ms;
    return 0;
}
