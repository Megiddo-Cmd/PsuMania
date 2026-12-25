#pragma once

#include "psum_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================
 * input.c
 * ============================================================ */
void    input_init(InputState *in);
void    input_poll(InputState *in, uint32_t dt_ms);
int     input_lane_pressed(const InputState *in, uint8_t lane);
int     input_lane_held(const InputState *in, uint8_t lane);
int     input_lane_released(const InputState *in, uint8_t lane);

/* ============================================================
 * judge.c
 * ============================================================ */
void    judge_init(JudgeState *js);
void    judge_update(JudgeState *js, ChartData *chart, const InputState *in,
                     uint32_t song_time_ms, uint32_t dt_ms);
int     judge_is_song_complete(const ChartData *chart, uint32_t song_time_ms);
float   judge_accuracy_percent(const JudgeState *js);

/* ============================================================
 * audio.c
 * ============================================================ */
int     audio_init(void);
void    audio_shutdown(void);
int     audio_open_pcm(const char *pcm_path);
void    audio_play(void);
void    audio_stop(void);
int     audio_is_playing(void);
uint32_t audio_get_song_time_ms(int32_t offset_ms);
uint64_t audio_get_played_samples(void);
void    audio_set_test_tone(int enabled);

/* ============================================================
 * audio_decode.c (minimp3 / stb_vorbis single-header auto-enable)
 * ============================================================ */
int     audio_decode_mp3_to_pcm(const uint8_t *mp3_data, size_t mp3_size,
                                const char *out_pcm_path);
int     audio_decode_ogg_to_pcm(const uint8_t *ogg_data, size_t ogg_size,
                                const char *out_pcm_path);

/* ============================================================
 * cache.c
 * ============================================================ */
int     cache_ensure_dir(const char *path);
int     cache_load_chart(const char *chart_path, ChartData *chart);
int     cache_save_chart(const char *chart_path, const ChartData *chart);
void    cache_make_song_dir(const char *osz_name, char *out_dir, size_t out_size);

/* ============================================================
 * osu_parser.c
 * ============================================================ */
int     osu_parse_buffer(const char *buf, size_t len, ChartData *chart,
                         int promote_4k_stick);
void    osu_sort_notes(RuntimeNote *notes, uint32_t count);

/* ============================================================
 * fs_osz.c
 * ============================================================ */
int     fs_osz_scan_songs(SongMeta *out_songs, int max_songs);
int     fs_osz_load_or_build(SongMeta *meta, ChartData *chart,
                             int promote_4k_stick);
int     fs_osz_extract_entry(const char *zip_path, const char *entry_name,
                             uint8_t **out_buf, size_t *out_size);
int     fs_osz_convert_wav_to_pcm(const char *wav_data, size_t wav_size,
                                  const char *out_pcm_path);

/* ============================================================
 * render.c
 * ============================================================ */
int     render_init(void);
void    render_shutdown(void);
void    render_begin_frame(void);
void    render_end_frame(void);
void    render_title_screen(uint32_t elapsed_ms);
void    render_select_screen(const SongMeta *songs, int song_count,
                             int selected_idx, const char *status_msg);
void    render_play_screen(const ChartData *chart, const JudgeState *js,
                           const InputState *in, uint32_t song_time_ms,
                           float scroll_speed, uint32_t fps);
void    render_result_screen(const ChartData *chart, const JudgeState *js);

#ifdef __cplusplus
}
#endif
