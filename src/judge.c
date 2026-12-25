#include "psum_api.h"

#include <stdlib.h>
#include <string.h>

static uint32_t g_hold_release_ms[PSUM_MAX_CHART_NOTES];

static void apply_judgment(JudgeState *js, uint8_t lane, JudgeKind kind,
                           int32_t delta_ms) {
    js->last_judge          = kind;
    js->last_delta_ms       = delta_ms;
    js->last_judge_timer_ms = 450u;

    if (lane < PSUM_MAX_LANES) {
        js->lane_flash_ms[lane]   = 180u;
        js->lane_flash_kind[lane] = (uint8_t)kind;
    }

    switch (kind) {
        case JUDGE_PERFECT:
            js->perfect_count++;
            js->combo++;
            js->score += 300u + (js->combo * 2u);
            break;
        case JUDGE_GREAT:
            js->great_count++;
            js->combo++;
            js->score += 200u + js->combo;
            break;
        case JUDGE_GOOD:
            js->good_count++;
            js->combo++;
            js->score += 100u;
            break;
        case JUDGE_MISS:
            js->miss_count++;
            js->combo = 0u;
            break;
        default:
            break;
    }

    if (js->combo > js->max_combo) {
        js->max_combo = js->combo;
    }
}

void judge_init(JudgeState *js) {
    memset(js, 0, sizeof(*js));
    memset(g_hold_release_ms, 0, sizeof(g_hold_release_ms));
}

static JudgeKind classify_delta(int32_t abs_delta) {
    if (abs_delta <= JUDGE_WIN_PERFECT_MS) return JUDGE_PERFECT;
    if (abs_delta <= JUDGE_WIN_GREAT_MS)   return JUDGE_GREAT;
    if (abs_delta <= JUDGE_WIN_GOOD_MS)    return JUDGE_GOOD;
    return JUDGE_MISS;
}

void judge_update(JudgeState *js, ChartData *chart, const InputState *in,
                  uint32_t song_time_ms, uint32_t dt_ms) {
    /* Decay visual feedback timers */
    if (js->last_judge_timer_ms > dt_ms) {
        js->last_judge_timer_ms -= dt_ms;
    } else {
        js->last_judge_timer_ms = 0u;
    }

    for (uint8_t l = 0; l < PSUM_MAX_LANES; l++) {
        if (js->lane_flash_ms[l] > dt_ms) {
            js->lane_flash_ms[l] -= dt_ms;
        } else {
            js->lane_flash_ms[l] = 0u;
        }
    }

    if (!chart || !chart->notes || chart->note_count == 0) {
        return;
    }

    /* 1. Process fresh lane hits (earliest pending note within miss window) */
    for (uint8_t lane = 0; lane < MODE_5B; lane++) {
        if (!input_lane_pressed(in, lane)) {
            continue;
        }

        int32_t  best_idx   = -1;
        int32_t  best_delta = 0;
        int32_t  best_abs   = JUDGE_WIN_MISS_MS + 1;

        for (uint32_t i = 0; i < chart->note_count; i++) {
            RuntimeNote *n = &chart->notes[i];
            if (n->state != NOTE_STATE_PENDING || n->lane != lane) {
                continue;
            }
            int32_t delta = (int32_t)song_time_ms - (int32_t)n->time_ms;
            int32_t ad    = delta < 0 ? -delta : delta;

            /* Stop scanning once notes are far in the future */
            if (delta < -JUDGE_WIN_MISS_MS) {
                break;
            }
            if (ad <= JUDGE_WIN_MISS_MS && ad < best_abs) {
                best_abs   = ad;
                best_delta = delta;
                best_idx   = (int32_t)i;
            }
        }

        if (best_idx >= 0) {
            RuntimeNote *n = &chart->notes[best_idx];
            JudgeKind kind = classify_delta(best_abs);
            n->judge_delta_ms = best_delta;

            if (kind == JUDGE_MISS) {
                n->state = NOTE_STATE_MISSED;
                apply_judgment(js, lane, JUDGE_MISS, best_delta);
            } else if (n->duration_ms > 0u) {
                n->head_hit = 1u;
                n->state    = NOTE_STATE_HOLDING;
                g_hold_release_ms[best_idx] = 0u;
                apply_judgment(js, lane, kind, best_delta);
            } else {
                n->state = NOTE_STATE_HIT;
                apply_judgment(js, lane, kind, best_delta);
            }
        }
    }

    /* 2. Update active HOLD notes and mark overdue PENDING notes as MISS */
    for (uint32_t i = 0; i < chart->note_count; i++) {
        RuntimeNote *n = &chart->notes[i];

        if (n->state == NOTE_STATE_PENDING) {
            int32_t late = (int32_t)song_time_ms - (int32_t)n->time_ms;
            if (late > JUDGE_WIN_MISS_MS) {
                n->state          = NOTE_STATE_MISSED;
                n->judge_delta_ms = late;
                apply_judgment(js, n->lane, JUDGE_MISS, late);
            }
        } else if (n->state == NOTE_STATE_HOLDING) {
            uint32_t tail_ms = n->time_ms + n->duration_ms;

            if (song_time_ms >= tail_ms) {
                n->state = NOTE_STATE_HIT;
                js->score += 100u;
                if (n->lane < PSUM_MAX_LANES) {
                    js->lane_flash_ms[n->lane]   = 150u;
                    js->lane_flash_kind[n->lane] = (uint8_t)JUDGE_PERFECT;
                }
            } else if (!input_lane_held(in, n->lane)) {
                g_hold_release_ms[i] += dt_ms;
                if (g_hold_release_ms[i] >= HOLD_BREAK_GRACE_MS) {
                    n->state = NOTE_STATE_MISSED;
                    apply_judgment(js, n->lane, JUDGE_MISS,
                                   (int32_t)song_time_ms - (int32_t)tail_ms);
                }
            } else {
                g_hold_release_ms[i] = 0u;
            }
        }
    }
}

int judge_is_song_complete(const ChartData *chart, uint32_t song_time_ms) {
    if (!chart || chart->note_count == 0) {
        return 1;
    }
    return song_time_ms > (chart->end_time_ms + 1500u);
}

float judge_accuracy_percent(const JudgeState *js) {
    uint32_t total = js->perfect_count + js->great_count +
                     js->good_count + js->miss_count;
    if (total == 0u) {
        return 100.0f;
    }
    float weighted = (float)js->perfect_count * 1.0f +
                     (float)js->great_count   * 0.7f +
                     (float)js->good_count    * 0.35f;
    return (weighted / (float)total) * 100.0f;
}
