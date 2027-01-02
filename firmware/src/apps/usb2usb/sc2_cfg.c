// sc2_cfg.c - defaults and validation. SPDX-License-Identifier: Apache-2.0
#include "sc2_cfg.h"
#include <string.h>

sc2_cfg_t sc2_cfg;

void sc2_cfg_defaults(sc2_cfg_t* c)
{
    static const uint8_t map[SC2_MAP_SLOTS] = {
        [SRC_A] = OUT_BOTTOM, [SRC_B] = OUT_RIGHT, [SRC_X] = OUT_LEFT, [SRC_Y] = OUT_TOP,
        [SRC_LB] = OUT_L1, [SRC_RB] = OUT_R1, [SRC_LT] = OUT_L2, [SRC_RT] = OUT_R2,
        [SRC_L3] = OUT_L3, [SRC_R3] = OUT_R3, [SRC_BACK] = OUT_BACK, [SRC_START] = OUT_START,
        [SRC_STEAM] = OUT_HOME, [SRC_QAM] = OUT_CAPTURE,
        [SRC_DU] = OUT_DU, [SRC_DD] = OUT_DD, [SRC_DL] = OUT_DL, [SRC_DR] = OUT_DR,
        [SRC_L4] = OUT_TOP, [SRC_R4] = OUT_RIGHT, [SRC_L5] = OUT_LEFT, [SRC_R5] = OUT_BOTTOM,
        [SRC_RPAD] = OUT_R3,
    };
    memset(c, 0, sizeof(*c));
    c->version = SC2_CFG_VERSION;
    for (int i = 0; i < PROFILE_COUNT; i++) {
        sc2_profile_t* p = &c->p[i];
        memcpy(p->map, map, sizeof(map));
        p->lpad_mode = PAD_DPAD; p->rpad_mode = PAD_RIGHT_STICK;
        p->lpad_sens = p->rpad_sens = 100;
        p->trigger_point = 16;
        p->rumble = 100;
        p->gyro_pitch = p->gyro_yaw = p->gyro_roll = 100;
    }
    // PS5: each pad is its half of the touchpad and presses it. (Capture = touchpad press.)
    sc2_profile_t* p = &c->p[PROFILE_PS5];
    p->lpad_mode = p->rpad_mode = PAD_TOUCH_HALF;
    p->map[SRC_LPAD] = p->map[SRC_RPAD] = OUT_CAPTURE;
}

bool sc2_cfg_upgrade(sc2_cfg_t* out, const uint8_t* d, uint32_t len)
{
    sc2_cfg_defaults(out);
    if (len == sizeof(*out) && d[0] == SC2_CFG_VERSION) memcpy(out, d, len);
    else if (len == 104 && d[0] == 1) {           // 1.0: Xbox and Switch layouts only
        memcpy(out, d, len);
        out->version = SC2_CFG_VERSION;
    } else return false;
    if (sc2_cfg_valid(out)) return true;
    sc2_cfg_defaults(out);
    return false;
}

bool sc2_cfg_valid(const sc2_cfg_t* c)
{
    if (c->version != SC2_CFG_VERSION || c->start_mode >= START_COUNT || c->idle_off > 120) return false;
    if (c->mouse_speed > 250 || c->scroll_speed > 250 || c->scroll_flip > 1 || c->mouse_rstick >= RSTICK_COUNT || c->pad_haptics >= HAPTICS_COUNT) return false;
    for (int i = 0; i < PROFILE_COUNT; i++) {
        const sc2_profile_t* p = &c->p[i];
        for (int s = 0; s < SC2_MAP_SLOTS; s++) if (p->map[s] >= OUT_COUNT) return false;
        if (p->lpad_mode >= PAD_MODE_COUNT || p->rpad_mode >= PAD_MODE_COUNT) return false;
        if (p->lpad_sens < 10 || p->lpad_sens > 200 || p->rpad_sens < 10 || p->rpad_sens > 200) return false;
        if (p->lstick_dead > 50 || p->rstick_dead > 50) return false;
        if (p->trigger_point < 1 || p->trigger_point > 100 || p->rumble > 200) return false;
        if (p->gyro_pitch > 250 || p->gyro_yaw > 250 || p->gyro_roll > 250) return false;
        if (p->invert & ~INV_FLAGS) return false;
    }
    return true;
}
