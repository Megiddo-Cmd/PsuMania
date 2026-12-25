#include "psum_api.h"

#include <pspkernel.h>

void psum_write_resampled_stereo_chunk(SceUID out_fd,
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
