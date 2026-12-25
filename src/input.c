#include "psum_api.h"

#include <pspctrl.h>
#include <string.h>

void input_init(InputState *in) {
    memset(in, 0, sizeof(*in));
    in->analog_x = STICK_CENTER;
    in->analog_y = STICK_CENTER;
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
}

void input_poll(InputState *in, uint32_t dt_ms) {
    SceCtrlData pad;
    sceCtrlPeekBufferPositive(&pad, 1);

    in->buttons_prev     = in->buttons_cur;
    in->buttons_cur      = pad.Buttons;
    in->buttons_pressed  = in->buttons_cur & ~in->buttons_prev;
    in->buttons_released = ~in->buttons_cur & in->buttons_prev;

    in->analog_x = pad.Lx;
    in->analog_y = pad.Ly;

    int dx = (int)pad.Lx - STICK_CENTER;
    int8_t new_dir = 0;
    if (dx <= -STICK_DEADZONE)     new_dir = -1;
    else if (dx >= STICK_DEADZONE) new_dir =  1;

    in->stick_pressed = 0;
    if (new_dir != 0) {
        if (in->stick_dir == 0) {
            in->stick_pressed = 1; /* edge trigger: neutral -> deflected */
        }
        in->stick_held = 1;
        in->neutral_ms = 0;
    } else {
        in->neutral_ms += dt_ms;
        if (in->neutral_ms >= STICK_RELEASE_MS) {
            in->stick_held = 0;
        }
    }
    in->stick_dir = new_dir;
}

static uint32_t lane_button_mask(uint8_t lane) {
    switch (lane) {
        case 0: return PSP_CTRL_LEFT;
        case 1: return PSP_CTRL_UP | PSP_CTRL_DOWN;
        case 3: return PSP_CTRL_SQUARE | PSP_CTRL_TRIANGLE;
        case 4: return PSP_CTRL_CIRCLE | PSP_CTRL_CROSS;
        default: return 0u;
    }
}

int input_lane_pressed(const InputState *in, uint8_t lane) {
    if (lane == PSUM_STICK_LANE) {
        return in->stick_pressed != 0;
    }
    uint32_t mask = lane_button_mask(lane);
    return (in->buttons_pressed & mask) != 0;
}

int input_lane_held(const InputState *in, uint8_t lane) {
    if (lane == PSUM_STICK_LANE) {
        return in->stick_held != 0;
    }
    uint32_t mask = lane_button_mask(lane);
    return (in->buttons_cur & mask) != 0;
}

int input_lane_released(const InputState *in, uint8_t lane) {
    if (lane == PSUM_STICK_LANE) {
        return (in->stick_held == 0) && (in->neutral_ms >= STICK_RELEASE_MS);
    }
    uint32_t mask = lane_button_mask(lane);
    return (in->buttons_released & mask) != 0;
}
