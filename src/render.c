#include "psum_api.h"

#include <pspdisplay.h>
#include <pspgu.h>
#include <pspkernel.h>
#include <stdio.h>
#include <string.h>

#define BUF_WIDTH      512
#define SCR_WIDTH      PSUM_SCREEN_W
#define SCR_HEIGHT     PSUM_SCREEN_H
#define FRAME_SIZE     (BUF_WIDTH * SCR_HEIGHT * 4)

#define FIELD_CX       240.0f
#define TOP_Y          24.0f
#define JUDGE_Y        236.0f
#define TOP_HALF_W     56.0f
#define BOT_HALF_W     158.0f

#define ABGR(a,b,g,r)  (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | \
                        ((uint32_t)(g) << 8)  | ((uint32_t)(r)))

static unsigned int __attribute__((aligned(16))) g_gu_list[262144];

typedef struct {
    uint32_t color;
    float x, y, z;
} ColorVertex;

static void draw_quad(float x0, float y0, float x1, float y1,
                      float x2, float y2, float x3, float y3,
                      uint32_t c0, uint32_t c1, uint32_t c2, uint32_t c3) {
    ColorVertex *v = (ColorVertex *)sceGuGetMemory(6 * sizeof(ColorVertex));
    v[0].color = c0; v[0].x = x0; v[0].y = y0; v[0].z = 0.0f;
    v[1].color = c1; v[1].x = x1; v[1].y = y1; v[1].z = 0.0f;
    v[2].color = c2; v[2].x = x2; v[2].y = y2; v[2].z = 0.0f;

    v[3].color = c0; v[3].x = x0; v[3].y = y0; v[3].z = 0.0f;
    v[4].color = c2; v[4].x = x2; v[4].y = y2; v[4].z = 0.0f;
    v[5].color = c3; v[5].x = x3; v[5].y = y3; v[5].z = 0.0f;

    sceGuDrawArray(GU_TRIANGLES,
                   GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D,
                   6, NULL, v);
}

static void draw_rect(float x, float y, float w, float h, uint32_t color) {
    draw_quad(x, y, x + w, y, x + w, y + h, x, y + h,
              color, color, color, color);
}

static void draw_line(float x0, float y0, float x1, float y1, uint32_t color) {
    ColorVertex *v = (ColorVertex *)sceGuGetMemory(2 * sizeof(ColorVertex));
    v[0].color = color; v[0].x = x0; v[0].y = y0; v[0].z = 0.0f;
    v[1].color = color; v[1].x = x1; v[1].y = y1; v[1].z = 0.0f;
    sceGuDrawArray(GU_LINES,
                   GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D,
                   2, NULL, v);
}

/* Perspective depth helper: maps normalized linear depth u in [0..1]
 * (0 = vanishing top, 1 = judge line) to perspective y and x */
static float persp_y(float u) {
    float p = u * u * 0.45f + u * 0.55f;
    return TOP_Y + p * (JUDGE_Y - TOP_Y);
}

static float field_half_w(float y) {
    float t = (y - TOP_Y) / (JUDGE_Y - TOP_Y);
    if (t < 0.0f) t = 0.0f;
    if (t > 1.25f) t = 1.25f;
    return TOP_HALF_W + t * (BOT_HALF_W - TOP_HALF_W);
}

static float lane_edge_x(float y, int edge) {
    float hw = field_half_w(y);
    float frac = (float)edge / (float)MODE_5B;
    return (FIELD_CX - hw) + frac * (hw * 2.0f);
}

/* Compact 3x5 bitmap font for crisp GU-native HUD rendering */
static uint16_t glyph_3x5(char c) {
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    switch (c) {
        case 'A': return 0x7BEA; case 'B': return 0x6AEB; case 'C': return 0x7247;
        case 'D': return 0x6B6B; case 'E': return 0x73CF; case 'F': return 0x73C9;
        case 'G': return 0x72EF; case 'H': return 0x5BED; case 'I': return 0x7497;
        case 'J': return 0x124E; case 'K': return 0x5AED; case 'L': return 0x4927;
        case 'M': return 0x5F6D; case 'N': return 0x7B6D; case 'O': return 0x7B6F;
        case 'P': return 0x7BC9; case 'Q': return 0x7B6B; case 'R': return 0x7BCD;
        case 'S': return 0x739E; case 'T': return 0x7492; case 'U': return 0x5B6F;
        case 'V': return 0x5B6A; case 'W': return 0x5B7D; case 'X': return 0x5AAD;
        case 'Y': return 0x5A92; case 'Z': return 0x72A7;
        case '0': return 0x7B6F; case '1': return 0x2492; case '2': return 0x73A7;
        case '3': return 0x739F; case '4': return 0x5BCF; case '5': return 0x79CF;
        case '6': return 0x79EF; case '7': return 0x7249; case '8': return 0x7BEF;
        case '9': return 0x7BCF;
        case ':': return 0x0410; case '-': return 0x01C0; case '+': return 0x05D0;
        case '.': return 0x0002; case '/': return 0x12A4; case '!': return 0x2482;
        case '%': return 0x52A5; case '(': return 0x2492; case ')': return 0x2492;
        case '>': return 0x4914; case '<': return 0x1491;
        case ' ': default: return 0x0000;
    }
}

static void draw_text(float x, float y, float scale, uint32_t color, const char *str) {
    float cx = x;
    while (str && *str) {
        uint16_t bits = glyph_3x5(*str);
        if (bits != 0) {
            for (int row = 0; row < 5; row++) {
                for (int col = 0; col < 3; col++) {
                    int shift = 14 - (row * 3 + col);
                    if ((bits >> shift) & 1) {
                        draw_rect(cx + (float)col * scale,
                                  y + (float)row * scale,
                                  scale, scale, color);
                    }
                }
            }
        }
        cx += 4.0f * scale;
        str++;
    }
}

static void draw_text_centered(float y, float scale, uint32_t color, const char *str) {
    float len = (float)strlen(str);
    float w = len * 4.0f * scale;
    draw_text(((float)SCR_WIDTH - w) * 0.5f, y, scale, color, str);
}

static uint32_t lane_base_color(uint8_t lane) {
    switch (lane) {
        case 0: return ABGR(255, 255, 160, 70);  /* cool cyan-blue */
        case 1: return ABGR(255, 255, 220, 120); /* light sky */
        case 2: return ABGR(255, 60,  200, 255); /* gold/amber for stick lane */
        case 3: return ABGR(255, 255, 220, 120); /* light sky */
        case 4: return ABGR(255, 255, 160, 70);  /* cool cyan-blue */
        default: return ABGR(255, 220, 220, 220);
    }
}

int render_init(void) {
    void *fbp0 = (void *)0;
    void *fbp1 = (void *)FRAME_SIZE;
    void *zbp  = (void *)(FRAME_SIZE * 2);

    sceGuInit();
    sceGuStart(GU_DIRECT, g_gu_list);
    sceGuDrawBuffer(GU_PSM_8888, fbp0, BUF_WIDTH);
    sceGuDispBuffer(SCR_WIDTH, SCR_HEIGHT, fbp1, BUF_WIDTH);
    sceGuDepthBuffer(zbp, BUF_WIDTH);

    sceGuOffset(2048 - (SCR_WIDTH / 2), 2048 - (SCR_HEIGHT / 2));
    sceGuViewport(2048, 2048, SCR_WIDTH, SCR_HEIGHT);
    sceGuScissor(0, 0, SCR_WIDTH, SCR_HEIGHT);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDisable(GU_TEXTURE_2D);
    sceGuShadeModel(GU_SMOOTH);

    sceGuEnable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);

    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);
    return 0;
}

void render_shutdown(void) {
    sceGuTerm();
}

void render_begin_frame(void) {
    sceGuStart(GU_DIRECT, g_gu_list);
    sceGuClearColor(ABGR(255, 26, 16, 12));
    sceGuClear(GU_COLOR_BUFFER_BIT);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
}

void render_end_frame(void) {
    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuSwapBuffers();
}

void render_title_screen(uint32_t elapsed_ms) {
    /* Decorative perspective background lines */
    uint32_t bg_top = ABGR(255, 42, 24, 18);
    uint32_t bg_bot = ABGR(255, 18, 12, 10);
    draw_quad(0, 0, SCR_WIDTH, 0, SCR_WIDTH, SCR_HEIGHT, 0, SCR_HEIGHT,
              bg_top, bg_top, bg_bot, bg_bot);

    for (int i = 0; i <= MODE_5B; i++) {
        uint32_t lc = (i == 2 || i == 3) ? ABGR(140, 60, 190, 255)
                                         : ABGR(80,  220, 160, 90);
        draw_line(lane_edge_x(TOP_Y, i), TOP_Y,
                  lane_edge_x(JUDGE_Y + 20.0f, i), JUDGE_Y + 20.0f, lc);
    }

    draw_text_centered(78.0f, 6.0f, ABGR(255, 255, 245, 235), "PSU!MANIA");
    draw_text_centered(120.0f, 2.0f, ABGR(255, 70, 200, 255), "5B PSP RHYTHM ENGINE");

    if ((elapsed_ms / 500u) % 2u == 0u) {
        draw_text_centered(186.0f, 2.2f, ABGR(255, 255, 255, 255), "PRESS START OR CROSS");
    }

    draw_text_centered(242.0f, 1.5f, ABGR(255, 175, 165, 155), "CENTER LANE: ANALOG STICK");
}

void render_select_screen(const SongMeta *songs, int song_count,
                          int selected_idx, const char *status_msg) {
    draw_rect(0, 0, SCR_WIDTH, 34, ABGR(255, 45, 30, 24));
    draw_text(16.0f, 11.0f, 2.2f, ABGR(255, 255, 240, 220), "SONG SELECT");
    draw_text(332.0f, 14.0f, 1.5f, ABGR(255, 80, 200, 255), "X:PLAY  O:BACK");

    if (song_count <= 0) {
        draw_text_centered(112.0f, 2.0f, ABGR(255, 220, 210, 200), "NO .OSZ FILES FOUND");
        draw_text_centered(138.0f, 1.5f, ABGR(255, 150, 150, 150),
                           "COPY .OSZ TO SONGS FOLDER");
        draw_text_centered(166.0f, 1.5f, ABGR(255, 80, 200, 255),
                           "PRESS CROSS FOR DEMO CHART");
    } else {
        int start = selected_idx - 3;
        if (start < 0) start = 0;
        for (int i = 0; i < 7 && (start + i) < song_count; i++) {
            int idx = start + i;
            float y = 48.0f + (float)i * 28.0f;
            int sel = (idx == selected_idx);

            draw_rect(20.0f, y, 440.0f, 24.0f,
                      sel ? ABGR(255, 70, 52, 42) : ABGR(180, 32, 22, 18));
            if (sel) {
                draw_rect(20.0f, y, 5.0f, 24.0f, ABGR(255, 60, 200, 255));
            }
            draw_text(32.0f, y + 6.0f, 1.8f,
                      sel ? ABGR(255, 255, 255, 255) : ABGR(255, 200, 195, 190),
                      songs[idx].title);
            if (songs[idx].has_chart_cache) {
                draw_text(404.0f, y + 8.0f, 1.3f, ABGR(255, 120, 240, 140), "CACHE");
            }
        }
    }

    if (status_msg && status_msg[0]) {
        draw_rect(0, 246, SCR_WIDTH, 26, ABGR(220, 22, 16, 14));
        draw_text(16.0f, 255.0f, 1.5f, ABGR(255, 240, 220, 120), status_msg);
    }
}

void render_play_screen(const ChartData *chart, const JudgeState *js,
                        const InputState *in, uint32_t song_time_ms,
                        float scroll_speed, uint32_t fps) {
    /* 1. Playfield lane backgrounds */
    for (int lane = 0; lane < MODE_5B; lane++) {
        uint32_t bg_top, bg_bot;
        if (lane == PSUM_STICK_LANE) {
            bg_top = ABGR(215, 30, 36, 48);
            bg_bot = ABGR(235, 22, 34, 52);
        } else {
            bg_top = ABGR(200, 30, 22, 18);
            bg_bot = ABGR(220, 24, 18, 15);
        }
        draw_quad(lane_edge_x(TOP_Y, lane),     TOP_Y,
                  lane_edge_x(TOP_Y, lane + 1), TOP_Y,
                  lane_edge_x(JUDGE_Y, lane + 1), JUDGE_Y,
                  lane_edge_x(JUDGE_Y, lane),     JUDGE_Y,
                  bg_top, bg_top, bg_bot, bg_bot);
    }

    /* 2. Lane dividers (thicker gold frame around center stick lane) */
    for (int e = 0; e <= MODE_5B; e++) {
        int is_stick_edge = (e == PSUM_STICK_LANE || e == PSUM_STICK_LANE + 1);
        uint32_t col = is_stick_edge ? ABGR(255, 65, 205, 255)
                                     : ABGR(140, 180, 160, 150);
        float tx = lane_edge_x(TOP_Y, e);
        float bx = lane_edge_x(JUDGE_Y, e);
        draw_line(tx, TOP_Y, bx, JUDGE_Y, col);
        if (is_stick_edge) {
            draw_line(tx + 1.0f, TOP_Y, bx + 1.0f, JUDGE_Y, col);
        }
    }

    /* 3. Additive lane press & hit-flash highlights */
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE, 0, 0);
    for (int lane = 0; lane < MODE_5B; lane++) {
        int held = input_lane_held(in, (uint8_t)lane);
        uint32_t flash = js->lane_flash_ms[lane];
        if (held || flash > 0) {
            uint32_t base = lane_base_color((uint8_t)lane) & 0x00FFFFFFu;
            uint32_t alpha = held ? 60u : 0u;
            if (flash > 0) {
                alpha += (flash * 110u) / 180u;
                if (alpha > 180u) alpha = 180u;
            }
            uint32_t c_bot = (alpha << 24) | base;
            uint32_t c_top = 0x00000000u | base;
            draw_quad(lane_edge_x(TOP_Y, lane),       TOP_Y,
                      lane_edge_x(TOP_Y, lane + 1),   TOP_Y,
                      lane_edge_x(JUDGE_Y, lane + 1), JUDGE_Y,
                      lane_edge_x(JUDGE_Y, lane),     JUDGE_Y,
                      c_top, c_top, c_bot, c_bot);
        }
    }
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);

    /* 4. Judgment line */
    draw_rect(lane_edge_x(JUDGE_Y, 0), JUDGE_Y - 2.0f,
              lane_edge_x(JUDGE_Y, MODE_5B) - lane_edge_x(JUDGE_Y, 0),
              5.0f, ABGR(255, 255, 255, 255));
    draw_rect(lane_edge_x(JUDGE_Y, PSUM_STICK_LANE), JUDGE_Y - 3.0f,
              lane_edge_x(JUDGE_Y, PSUM_STICK_LANE + 1) - lane_edge_x(JUDGE_Y, PSUM_STICK_LANE),
              7.0f, ABGR(255, 60, 210, 255));

    /* 5. Notes & Hold Bodies */
    float approach_ms = 1200.0f / (scroll_speed > 0.25f ? scroll_speed : 1.0f);
    if (chart && chart->notes) {
        for (uint32_t i = 0; i < chart->note_count; i++) {
            const RuntimeNote *n = &chart->notes[i];
            if (n->state == NOTE_STATE_HIT || n->state == NOTE_STATE_MISSED) {
                continue;
            }
            if (n->lane >= MODE_5B) continue;

            float dt_head = (float)((int32_t)n->time_ms - (int32_t)song_time_ms);
            float dt_tail = (float)((int32_t)(n->time_ms + n->duration_ms) - (int32_t)song_time_ms);

            if (dt_head > approach_ms) break;
            if (dt_tail < -160.0f) continue;

            uint32_t ncol = lane_base_color(n->lane);

            /* Hold body */
            if (n->duration_ms > 0u) {
                float u_head = 1.0f - (dt_head / approach_ms);
                float u_tail = 1.0f - (dt_tail / approach_ms);
                if (u_head > 1.0f) u_head = 1.0f;
                if (u_tail < 0.0f) u_tail = 0.0f;
                if (u_head > u_tail) {
                    float yh = persp_y(u_head);
                    float yt = persp_y(u_tail);
                    float pad_t = (lane_edge_x(yt, n->lane + 1) - lane_edge_x(yt, n->lane)) * 0.22f;
                    float pad_h = (lane_edge_x(yh, n->lane + 1) - lane_edge_x(yh, n->lane)) * 0.22f;
                    uint32_t body_col = (n->state == NOTE_STATE_HOLDING)
                                      ? ((230u << 24) | (ncol & 0x00FFFFFFu))
                                      : ((165u << 24) | (ncol & 0x00FFFFFFu));
                    draw_quad(lane_edge_x(yt, n->lane) + pad_t,     yt,
                              lane_edge_x(yt, n->lane + 1) - pad_t, yt,
                              lane_edge_x(yh, n->lane + 1) - pad_h, yh,
                              lane_edge_x(yh, n->lane) + pad_h,     yh,
                              body_col, body_col, body_col, body_col);
                }
            }

            /* Note head */
            if (n->state == NOTE_STATE_PENDING && dt_head >= -140.0f) {
                float u = 1.0f - (dt_head / approach_ms);
                if (u >= 0.0f && u <= 1.08f) {
                    float y = persp_y(u);
                    float x0 = lane_edge_x(y, n->lane) + 2.0f;
                    float x1 = lane_edge_x(y, n->lane + 1) - 2.0f;
                    float h = 5.0f + u * 6.0f;
                    draw_rect(x0, y - h * 0.5f, x1 - x0, h, ncol);
                    if (n->lane == PSUM_STICK_LANE) {
                        draw_rect(x0 + 2.0f, y - 1.5f, (x1 - x0) - 4.0f, 3.0f,
                                  ABGR(255, 255, 255, 255));
                    }
                }
            }
        }
    }

    /* 6. Analog stick deflection gauge under center lane */
    float gx0 = lane_edge_x(JUDGE_Y, PSUM_STICK_LANE);
    float gx1 = lane_edge_x(JUDGE_Y, PSUM_STICK_LANE + 1);
    float gmid = (gx0 + gx1) * 0.5f;
    float norm_x = ((float)in->analog_x - (float)STICK_CENTER) / 128.0f;
    draw_rect(gx0, JUDGE_Y + 12.0f, gx1 - gx0, 8.0f, ABGR(200, 35, 35, 35));
    draw_rect(gmid - 1.0f, JUDGE_Y + 10.0f, 2.0f, 12.0f, ABGR(255, 180, 180, 180));
    draw_rect(gmid + norm_x * ((gx1 - gx0) * 0.45f) - 4.0f, JUDGE_Y + 10.0f,
              8.0f, 12.0f,
              in->stick_held ? ABGR(255, 60, 220, 255) : ABGR(255, 220, 220, 220));

    /* 7. HUD (Score, Combo, Judgment, FPS) */
    char buf[64];
    snprintf(buf, sizeof(buf), "SCORE %07lu", (unsigned long)js->score);
    draw_text(10.0f, 10.0f, 1.8f, ABGR(255, 255, 255, 255), buf);

    snprintf(buf, sizeof(buf), "FPS %lu", (unsigned long)fps);
    draw_text(418.0f, 10.0f, 1.5f, ABGR(255, 160, 240, 160), buf);

    snprintf(buf, sizeof(buf), "ACC %.1f%%", (double)judge_accuracy_percent(js));
    draw_text(10.0f, 26.0f, 1.4f, ABGR(255, 200, 200, 200), buf);

    if (js->combo > 0) {
        snprintf(buf, sizeof(buf), "%lu", (unsigned long)js->combo);
        draw_text_centered(96.0f, 4.0f, ABGR(255, 255, 245, 210), buf);
    }

    if (js->last_judge_timer_ms > 0 && js->last_judge != JUDGE_NONE) {
        const char *jtxt = "";
        uint32_t jcol = ABGR(255, 255, 255, 255);
        switch (js->last_judge) {
            case JUDGE_PERFECT: jtxt = "PERFECT"; jcol = ABGR(255, 90, 235, 255); break;
            case JUDGE_GREAT:   jtxt = "GREAT";   jcol = ABGR(255, 120, 240, 130); break;
            case JUDGE_GOOD:    jtxt = "GOOD";    jcol = ABGR(255, 255, 190, 110); break;
            case JUDGE_MISS:    jtxt = "MISS";    jcol = ABGR(255, 90, 90, 255); break;
            default: break;
        }
        draw_text_centered(148.0f, 2.5f, jcol, jtxt);
    }
}

void render_result_screen(const ChartData *chart, const JudgeState *js) {
    draw_rect(0, 0, SCR_WIDTH, 38, ABGR(255, 45, 30, 24));
    draw_text_centered(11.0f, 2.5f, ABGR(255, 255, 240, 210), "RESULT");

    if (chart && chart->meta.title[0]) {
        draw_text_centered(52.0f, 1.8f, ABGR(255, 80, 205, 255), chart->meta.title);
    }

    char buf[64];
    snprintf(buf, sizeof(buf), "SCORE   %07lu", (unsigned long)js->score);
    draw_text(132.0f, 84.0f, 2.0f, ABGR(255, 255, 255, 255), buf);

    snprintf(buf, sizeof(buf), "ACC     %.2f%%", (double)judge_accuracy_percent(js));
    draw_text(132.0f, 108.0f, 1.8f, ABGR(255, 240, 235, 220), buf);

    snprintf(buf, sizeof(buf), "MAX CMB %lu", (unsigned long)js->max_combo);
    draw_text(132.0f, 130.0f, 1.8f, ABGR(255, 240, 235, 220), buf);

    snprintf(buf, sizeof(buf), "PERFECT %lu", (unsigned long)js->perfect_count);
    draw_text(132.0f, 156.0f, 1.6f, ABGR(255, 90, 235, 255), buf);

    snprintf(buf, sizeof(buf), "GREAT   %lu", (unsigned long)js->great_count);
    draw_text(132.0f, 174.0f, 1.6f, ABGR(255, 120, 240, 130), buf);

    snprintf(buf, sizeof(buf), "GOOD    %lu", (unsigned long)js->good_count);
    draw_text(132.0f, 192.0f, 1.6f, ABGR(255, 255, 190, 110), buf);

    snprintf(buf, sizeof(buf), "MISS    %lu", (unsigned long)js->miss_count);
    draw_text(132.0f, 210.0f, 1.6f, ABGR(255, 90, 90, 255), buf);

    draw_text_centered(246.0f, 1.6f, ABGR(255, 200, 200, 200), "CROSS OR START: SONG SELECT");
}
