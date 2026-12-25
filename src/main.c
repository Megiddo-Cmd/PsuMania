#include "psum_api.h"

#include <pspctrl.h>
#include <pspdisplay.h>
#include <pspkernel.h>
#include <psprtc.h>
#include <stdio.h>
#include <string.h>

PSP_MODULE_INFO("PsuMania", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);
PSP_HEAP_SIZE_KB(8192);

static volatile int g_app_running = 1;

/* Static memory pools to prevent heap fragmentation on PSP 24MB user RAM */
static RuntimeNote g_note_pool[PSUM_MAX_CHART_NOTES];
static SongMeta    g_songs[PSUM_MAX_SONGS];
static ChartData   g_chart;
static InputState  g_input;
static JudgeState  g_judge;

static int exit_callback(int arg1, int arg2, void *common) {
    (void)arg1; (void)arg2; (void)common;
    g_app_running = 0;
    return 0;
}

static int callback_thread(SceSize args, void *argp) {
    (void)args; (void)argp;
    int cbid = sceKernelCreateCallback("Exit Callback", exit_callback, NULL);
    sceKernelRegisterExitCallback(cbid);
    sceKernelSleepThreadCB();
    return 0;
}

static void setup_callbacks(void) {
    int thid = sceKernelCreateThread("update_thread", callback_thread,
                                     0x11, 0xFA0, 0, NULL);
    if (thid >= 0) {
        sceKernelStartThread(thid, 0, NULL);
    }
}

/* Built-in 5B demo chart for immediate PPSSPP verification without .osz files */
static void load_demo_chart(ChartData *chart) {
    memset(&chart->meta, 0, sizeof(chart->meta));
    strcpy(chart->meta.title, "PSU!MANIA 5B DEMO");
    strcpy(chart->meta.artist, "BUILTIN TEST");
    chart->meta.circle_size = MODE_5B;
    chart->meta.offset_ms   = 0;

    static const uint8_t pattern[] = { 0, 1, 2, 3, 4, 2, 1, 3, 0, 4, 2, 2 };
    uint32_t count = 0;
    uint32_t t = 1500u;
    for (int i = 0; i < 48 && count < chart->capacity; i++) {
        RuntimeNote *n = &chart->notes[count++];
        uint8_t lane = pattern[i % (int)(sizeof(pattern) / sizeof(pattern[0]))];
        n->time_ms        = t;
        n->duration_ms    = (i % 8 == 7) ? 500u : 0u;
        n->lane           = lane;
        n->type           = (lane == PSUM_STICK_LANE) ? NOTE_STICK
                          : (n->duration_ms > 0u)     ? NOTE_HOLD
                          :                             NOTE_TAP;
        n->state          = NOTE_STATE_PENDING;
        n->head_hit       = 0;
        n->judge_delta_ms = 0;
        t += (i % 8 == 7) ? 750u : 375u;
    }

    chart->header.magic      = PSUM_MAGIC;
    chart->header.version    = PSUM_VERSION;
    chart->header.lane_count = MODE_5B;
    chart->header.reserved   = 0;
    chart->header.note_count = count;
    chart->header.offset_ms  = 0;
    chart->note_count        = count;
    chart->end_time_ms       = t;
}

static void start_chart_play(const ChartData *chart) {
    judge_init(&g_judge);
    char pcm_path[PSUM_MAX_PATH];
    if (chart->meta.has_audio_cache && chart->meta.cache_dir[0]) {
        snprintf(pcm_path, sizeof(pcm_path), "%s/audio.pcm", chart->meta.cache_dir);
        if (audio_open_pcm(pcm_path) == 0) {
            audio_set_test_tone(0);
        } else {
            audio_open_pcm(NULL);
            audio_set_test_tone(1);
        }
    } else {
        audio_open_pcm(NULL);
        audio_set_test_tone(1);
    }
    audio_play();
}

int main(void) {
    setup_callbacks();
    input_init(&g_input);
    audio_init();
    render_init();

    g_chart.notes    = g_note_pool;
    g_chart.capacity = PSUM_MAX_CHART_NOTES;

    GameState state = STATE_TITLE;
    int song_count = fs_osz_scan_songs(g_songs, PSUM_MAX_SONGS);
    int selected_idx = 0;
    float scroll_speed = 1.6f;
    char status_msg[96];
    snprintf(status_msg, sizeof(status_msg),
             "FOUND %d .OSZ ARCHIVE(S)", song_count);

    uint64_t tick_res = sceRtcGetTickResolution();
    uint64_t last_tick = 0;
    sceRtcGetCurrentTick(&last_tick);

    uint32_t elapsed_ms = 0;
    uint32_t fps_frames = 0;
    uint32_t fps_timer_ms = 0;
    uint32_t fps_display = 60;

    while (g_app_running) {
        uint64_t now_tick = 0;
        sceRtcGetCurrentTick(&now_tick);
        uint32_t dt_ms = (uint32_t)(((now_tick - last_tick) * 1000ULL) / tick_res);
        if (dt_ms > 100u) dt_ms = 100u; /* clamp stalls */
        last_tick = now_tick;
        elapsed_ms += dt_ms;

        fps_frames++;
        fps_timer_ms += dt_ms;
        if (fps_timer_ms >= 1000u) {
            fps_display = fps_frames;
            fps_frames = 0;
            fps_timer_ms -= 1000u;
        }

        input_poll(&g_input, dt_ms);

        render_begin_frame();

        switch (state) {
            case STATE_TITLE:
                if (g_input.buttons_pressed & (PSP_CTRL_START | PSP_CTRL_CROSS)) {
                    song_count = fs_osz_scan_songs(g_songs, PSUM_MAX_SONGS);
                    snprintf(status_msg, sizeof(status_msg),
                             "FOUND %d .OSZ ARCHIVE(S)", song_count);
                    state = STATE_SELECT;
                }
                render_title_screen(elapsed_ms);
                break;

            case STATE_SELECT:
                if (g_input.buttons_pressed & PSP_CTRL_CIRCLE) {
                    state = STATE_TITLE;
                } else if (g_input.buttons_pressed & PSP_CTRL_UP) {
                    if (song_count > 0) {
                        selected_idx = (selected_idx - 1 + song_count) % song_count;
                    }
                } else if (g_input.buttons_pressed & PSP_CTRL_DOWN) {
                    if (song_count > 0) {
                        selected_idx = (selected_idx + 1) % song_count;
                    }
                } else if (g_input.buttons_pressed & (PSP_CTRL_CROSS | PSP_CTRL_START)) {
                    if (song_count <= 0) {
                        load_demo_chart(&g_chart);
                        start_chart_play(&g_chart);
                        state = STATE_PLAY;
                    } else {
                        snprintf(status_msg, sizeof(status_msg), "LOADING...");
                        if (fs_osz_load_or_build(&g_songs[selected_idx],
                                                 &g_chart, 1) == 0) {
                            start_chart_play(&g_chart);
                            state = STATE_PLAY;
                        } else {
                            snprintf(status_msg, sizeof(status_msg),
                                     "LOAD FAILED (NOT MANIA OR BAD ZIP)");
                        }
                    }
                }
                render_select_screen(g_songs, song_count, selected_idx, status_msg);
                break;

            case STATE_PLAY: {
                if (g_input.buttons_pressed & PSP_CTRL_SELECT) {
                    audio_stop();
                    state = STATE_SELECT;
                }
                uint32_t song_time_ms = audio_get_song_time_ms(g_chart.header.offset_ms);
                judge_update(&g_judge, &g_chart, &g_input, song_time_ms, dt_ms);
                render_play_screen(&g_chart, &g_judge, &g_input,
                                   song_time_ms, scroll_speed, fps_display);

                if (judge_is_song_complete(&g_chart, song_time_ms)) {
                    audio_stop();
                    state = STATE_RESULT;
                }
                break;
            }

            case STATE_RESULT:
                if (g_input.buttons_pressed & (PSP_CTRL_CROSS | PSP_CTRL_START)) {
                    state = STATE_SELECT;
                }
                render_result_screen(&g_chart, &g_judge);
                break;
        }

        render_end_frame();
    }

    audio_shutdown();
    render_shutdown();
    sceKernelExitGame();
    return 0;
}
