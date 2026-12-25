#include "psum_api.h"

#include <pspkernel.h>

extern void psum_write_resampled_stereo_chunk(SceUID out_fd,
                                              const int16_t *src,
                                              int src_frames,
                                              int channels,
                                              int src_rate,
                                              double *phase_acc);

#if defined(__has_include)
#  if __has_include("minimp3.h")
#    define PSUM_ENABLE_MINIMP3 1
#    define MINIMP3_ONLY_MP3
#    define MINIMP3_NO_SIMD
#    define MINIMP3_IMPLEMENTATION
#    include "minimp3.h"
#  endif
#endif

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
            psum_write_resampled_stereo_chunk(out_fd, pcm, samples,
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
