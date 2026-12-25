#include "psum_api.h"

#include <pspkernel.h>

extern void psum_write_resampled_stereo_chunk(SceUID out_fd,
                                              const int16_t *src,
                                              int src_frames,
                                              int channels,
                                              int src_rate,
                                              double *phase_acc);

#if defined(__has_include)
#  if __has_include("stb_vorbis.c")
#    define PSUM_ENABLE_STB_VORBIS 1
#    define STB_VORBIS_NO_STDIO
#    define STB_VORBIS_NO_PUSHDATA_API
#    include "stb_vorbis.c"
#  endif
#endif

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
        psum_write_resampled_stereo_chunk(out_fd, pcm, frames,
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
