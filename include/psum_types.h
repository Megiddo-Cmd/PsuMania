#pragma once

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================
 * Binary Format & Core Constants
 * ============================================================ */
#define PSUM_MAGIC             0x4D555350u /* "PSUM" */
#define PSUM_VERSION           1u
#define PSUM_MAX_LANES         6
#define PSUM_STICK_LANE        2           /* Center analog stick lane in 5B */

#define PSUM_SCREEN_W          480
#define PSUM_SCREEN_H          272

#define PSUM_AUDIO_RATE        44100u
#define PSUM_AUDIO_CHANNELS    2u

#define PSUM_MAX_SONGS         64
#define PSUM_MAX_CHART_NOTES   8192
#define PSUM_MAX_PATH          256
#define PSUM_MAX_TITLE         128

#define PSUM_BASE_DIR          "ms0:/PSP/GAME/PsuMania"
#define PSUM_SONGS_DIR         "ms0:/PSP/GAME/PsuMania/songs"
#define PSUM_CACHE_DIR         "ms0:/PSP/GAME/PsuMania/cache"

/* Judgment windows (ms, absolute delta) */
#define JUDGE_WIN_PERFECT_MS   33
#define JUDGE_WIN_GREAT_MS     66
#define JUDGE_WIN_GOOD_MS      100
#define JUDGE_WIN_MISS_MS      133
#define HOLD_BREAK_GRACE_MS    120

/* Analog stick settings */
#define STICK_CENTER           128
#define STICK_DEADZONE         36
#define STICK_RELEASE_MS       45u

/* ============================================================
 * Enumerations
 * ============================================================ */
typedef enum {
    MODE_4K = 4,
    MODE_5B = 5,
    MODE_6K = 6
} PlayMode;

typedef enum {
    NOTE_TAP   = 0,
    NOTE_HOLD  = 1,
    NOTE_STICK = 2
} NoteType;

typedef enum {
    NOTE_STATE_PENDING = 0,
    NOTE_STATE_HOLDING = 1,
    NOTE_STATE_HIT     = 2,
    NOTE_STATE_MISSED  = 3
} NoteState;

typedef enum {
    STATE_TITLE  = 0,
    STATE_SELECT = 1,
    STATE_PLAY   = 2,
    STATE_RESULT = 3
} GameState;

typedef enum {
    JUDGE_NONE    = 0,
    JUDGE_PERFECT = 1,
    JUDGE_GREAT   = 2,
    JUDGE_GOOD    = 3,
    JUDGE_MISS    = 4
} JudgeKind;

/* ============================================================
 * Disk Format (chart.bin)
 * ============================================================ */
typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint16_t version;
    uint8_t  lane_count;
    uint8_t  reserved;
    uint32_t note_count;
    int32_t  offset_ms;
} ChartHeader;

typedef struct __attribute__((packed)) {
    uint32_t time_ms;
    uint32_t duration_ms; /* 0 = TAP, >0 = HOLD */
    uint8_t  lane;
    uint8_t  type;        /* NoteType */
    uint16_t flags;
} ChartNoteDisk;

/* ============================================================
 * Runtime Data Structures
 * ============================================================ */
typedef struct {
    uint32_t time_ms;
    uint32_t duration_ms;
    uint8_t  lane;
    uint8_t  type;        /* NoteType */
    uint8_t  state;       /* NoteState */
    uint8_t  head_hit;    /* HOLD head judged flag */
    int32_t  judge_delta_ms;
} RuntimeNote;

typedef struct {
    char     title[PSUM_MAX_TITLE];
    char     artist[PSUM_MAX_TITLE];
    char     version[64];
    char     audio_filename[128];
    char     source_path[PSUM_MAX_PATH];
    char     cache_dir[PSUM_MAX_PATH];
    uint8_t  circle_size;
    int32_t  offset_ms;
    uint8_t  has_chart_cache;
    uint8_t  has_audio_cache;
} SongMeta;

typedef struct {
    ChartHeader  header;
    SongMeta     meta;
    RuntimeNote *notes;
    uint32_t     note_count;
    uint32_t     capacity;
    uint32_t     end_time_ms;
} ChartData;

typedef struct {
    uint32_t buttons_cur;
    uint32_t buttons_prev;
    uint32_t buttons_pressed;
    uint32_t buttons_released;

    uint8_t  analog_x;
    uint8_t  analog_y;
    int8_t   stick_dir;     /* -1: left, 0: neutral, +1: right */
    uint8_t  stick_pressed; /* 1-frame edge from neutral -> deflected */
    uint8_t  stick_held;    /* held past deadzone / release debounce */
    uint32_t neutral_ms;    /* accumulated neutral time */
} InputState;

typedef struct {
    uint32_t  combo;
    uint32_t  max_combo;
    uint32_t  score;
    uint32_t  perfect_count;
    uint32_t  great_count;
    uint32_t  good_count;
    uint32_t  miss_count;
    JudgeKind last_judge;
    int32_t   last_delta_ms;
    uint32_t  last_judge_timer_ms;
    uint32_t  lane_flash_ms[PSUM_MAX_LANES];
    uint8_t   lane_flash_kind[PSUM_MAX_LANES];
} JudgeState;

#ifdef __cplusplus
}
#endif
