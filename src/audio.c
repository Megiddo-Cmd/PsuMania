#include "psum_api.h"

#include <pspkernel.h>
#include <pspaudio.h>
#include <math.h>
#include <string.h>

/* 1024 stereo frames per PSP audio submission (~23.2ms @ 44.1kHz) */
#define AUDIO_CHUNK_FRAMES    1024u
#define AUDIO_FRAME_BYTES     (PSUM_AUDIO_CHANNELS * sizeof(int16_t))
#define AUDIO_RING_FRAMES     16384u
#define AUDIO_RING_SAMPLES    (AUDIO_RING_FRAMES * PSUM_AUDIO_CHANNELS)

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int      g_audio_ch     = -1;
static SceUID   g_audio_thid   = -1;
static SceUID   g_audio_sema   = -1;
static volatile int      g_running        = 0;
static volatile int      g_playing        = 0;
static volatile int      g_test_tone      = 0;
static volatile int      g_eof            = 0;
static volatile uint64_t g_played_samples = 0;

static SceUID   g_pcm_fd = -1;

/* Fixed static PCM ringbuffer & output scratch buffer (no heap churn) */
static int16_t  g_ring_buf[AUDIO_RING_SAMPLES];
static uint32_t g_ring_read  = 0;
static uint32_t g_ring_write = 0;
static uint32_t g_ring_count = 0; /* count of stereo frames stored */

static int16_t  g_out_buf[AUDIO_CHUNK_FRAMES * PSUM_AUDIO_CHANNELS]
    __attribute__((aligned(64)));

static float    g_tone_phase = 0.0f;

static void fill_ring_from_file(void) {
    if (g_pcm_fd < 0 || g_eof) return;

    while (g_ring_count + AUDIO_CHUNK_FRAMES <= AUDIO_RING_FRAMES) {
        uint32_t space_to_end = AUDIO_RING_FRAMES - g_ring_write;
        uint32_t to_read = space_to_end < AUDIO_CHUNK_FRAMES
                         ? space_to_end : AUDIO_CHUNK_FRAMES;
        int bytes_req = (int)(to_read * AUDIO_FRAME_BYTES);
        int bytes_got = sceIoRead(g_pcm_fd,
                                  &g_ring_buf[g_ring_write * PSUM_AUDIO_CHANNELS],
                                  bytes_req);
        if (bytes_got <= 0) {
            g_eof = 1;
            break;
        }
        uint32_t frames_got = (uint32_t)(bytes_got / (int)AUDIO_FRAME_BYTES);
        g_ring_write = (g_ring_write + frames_got) % AUDIO_RING_FRAMES;
        g_ring_count += frames_got;
        if (frames_got < to_read) {
            g_eof = 1;
            break;
        }
    }
}

static int audio_thread_func(SceSize args, void *argp) {
    (void)args;
    (void)argp;

    while (g_running) {
        if (!g_playing) {
            sceKernelDelayThread(2000);
            continue;
        }

        memset(g_out_buf, 0, sizeof(g_out_buf));

        if (g_pcm_fd >= 0) {
            fill_ring_from_file();
            uint32_t avail = g_ring_count < AUDIO_CHUNK_FRAMES
                           ? g_ring_count : AUDIO_CHUNK_FRAMES;
            for (uint32_t i = 0; i < avail; i++) {
                uint32_t idx = g_ring_read * PSUM_AUDIO_CHANNELS;
                g_out_buf[i * 2]     = g_ring_buf[idx];
                g_out_buf[i * 2 + 1] = g_ring_buf[idx + 1];
                g_ring_read = (g_ring_read + 1) % AUDIO_RING_FRAMES;
            }
            g_ring_count -= avail;
        } else if (g_test_tone) {
            /* Gentle 120 BPM metronome click so charts remain playable without audio.pcm */
            for (uint32_t i = 0; i < AUDIO_CHUNK_FRAMES; i++) {
                uint64_t s = g_played_samples + i;
                uint64_t beat_pos = s % (PSUM_AUDIO_RATE / 2u); /* 500ms beat */
                int16_t sample = 0;
                if (beat_pos < 900u) {
                    float env = 1.0f - ((float)beat_pos / 900.0f);
                    sample = (int16_t)(sinf(g_tone_phase) * 5500.0f * env);
                    g_tone_phase += (float)(2.0 * M_PI * 880.0 / (double)PSUM_AUDIO_RATE);
                    if (g_tone_phase > (float)(2.0 * M_PI)) {
                        g_tone_phase -= (float)(2.0 * M_PI);
                    }
                } else {
                    g_tone_phase = 0.0f;
                }
                g_out_buf[i * 2]     = sample;
                g_out_buf[i * 2 + 1] = sample;
            }
        }

        if (g_audio_ch >= 0) {
            sceAudioOutputBlocking(g_audio_ch, PSP_AUDIO_VOLUME_MAX, g_out_buf);
        } else {
            sceKernelDelayThread(23220);
        }

        sceKernelWaitSema(g_audio_sema, 1, NULL);
        g_played_samples += AUDIO_CHUNK_FRAMES;
        sceKernelSignalSema(g_audio_sema, 1);
    }

    return 0;
}

int audio_init(void) {
    g_audio_sema = sceKernelCreateSema("psum_audio_sema", 0, 1, 1, NULL);
    if (g_audio_sema < 0) {
        return -1;
    }

    g_audio_ch = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL,
                                   (int)AUDIO_CHUNK_FRAMES,
                                   PSP_AUDIO_FORMAT_STEREO);
    if (g_audio_ch < 0) {
        g_audio_ch = -1;
    }

    g_running        = 1;
    g_playing        = 0;
    g_played_samples = 0;

    g_audio_thid = sceKernelCreateThread("psum_audio",
                                         audio_thread_func,
                                         0x12, 0x10000, 0, NULL);
    if (g_audio_thid >= 0) {
        sceKernelStartThread(g_audio_thid, 0, NULL);
    }
    return 0;
}

void audio_shutdown(void) {
    g_playing = 0;
    g_running = 0;

    if (g_audio_thid >= 0) {
        sceKernelWaitThreadEnd(g_audio_thid, NULL);
        sceKernelDeleteThread(g_audio_thid);
        g_audio_thid = -1;
    }
    if (g_pcm_fd >= 0) {
        sceIoClose(g_pcm_fd);
        g_pcm_fd = -1;
    }
    if (g_audio_ch >= 0) {
        sceAudioChRelease(g_audio_ch);
        g_audio_ch = -1;
    }
    if (g_audio_sema >= 0) {
        sceKernelDeleteSema(g_audio_sema);
        g_audio_sema = -1;
    }
}

int audio_open_pcm(const char *pcm_path) {
    audio_stop();
    if (g_pcm_fd >= 0) {
        sceIoClose(g_pcm_fd);
        g_pcm_fd = -1;
    }

    g_ring_read  = 0;
    g_ring_write = 0;
    g_ring_count = 0;
    g_eof        = 0;

    if (!pcm_path || !pcm_path[0]) {
        return -1;
    }

    g_pcm_fd = sceIoOpen(pcm_path, PSP_O_RDONLY, 0);
    if (g_pcm_fd < 0) {
        return -1;
    }

    fill_ring_from_file();
    return 0;
}

void audio_play(void) {
    sceKernelWaitSema(g_audio_sema, 1, NULL);
    g_played_samples = 0;
    sceKernelSignalSema(g_audio_sema, 1);
    g_tone_phase = 0.0f;
    g_playing = 1;
}

void audio_stop(void) {
    g_playing = 0;
}

int audio_is_playing(void) {
    return g_playing;
}

void audio_set_test_tone(int enabled) {
    g_test_tone = enabled ? 1 : 0;
}

uint64_t audio_get_played_samples(void) {
    uint64_t s;
    sceKernelWaitSema(g_audio_sema, 1, NULL);
    s = g_played_samples;
    sceKernelSignalSema(g_audio_sema, 1);
    return s;
}

uint32_t audio_get_song_time_ms(int32_t offset_ms) {
    uint64_t s = audio_get_played_samples();
    int64_t ms = (int64_t)((s * 1000ULL) / (uint64_t)PSUM_AUDIO_RATE) + (int64_t)offset_ms;
    return ms < 0 ? 0u : (uint32_t)ms;
}
