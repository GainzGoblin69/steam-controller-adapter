// sc2_cfg.h - user settings for the Steam Controller adapter
// SPDX-License-Identifier: Apache-2.0
//
// sc2_cfg_t is also the wire format used by the web app (little endian, packed).
// Only append: keep offsets stable and bump SC2_CFG_VERSION when meaning changes.
#ifndef SC2_CFG_H
#define SC2_CFG_H
#include <stdint.h>
#include <stdbool.h>

#define SC2_FW_VERSION  "1.6.0"
#define SC2_CFG_VERSION 2   // 2: added the PS5 layout and touchpad pad modes

// Physical inputs (index into map[])
enum { SRC_A, SRC_B, SRC_X, SRC_Y, SRC_LB, SRC_RB, SRC_LT, SRC_RT, SRC_L3, SRC_R3,
       SRC_BACK, SRC_START, SRC_STEAM, SRC_QAM, SRC_DU, SRC_DD, SRC_DL, SRC_DR,
       SRC_L4, SRC_R4, SRC_L5, SRC_R5, SRC_LPAD, SRC_RPAD, SRC_LGRIP, SRC_RGRIP, SRC_COUNT };
#define SC2_MAP_SLOTS 28

// Outputs. Face buttons are positions: bottom, right, left, top.
enum { OUT_NONE, OUT_BOTTOM, OUT_RIGHT, OUT_LEFT, OUT_TOP, OUT_L1, OUT_R1, OUT_L2, OUT_R2,
       OUT_BACK, OUT_START, OUT_L3, OUT_R3, OUT_HOME, OUT_CAPTURE,
       OUT_DU, OUT_DD, OUT_DL, OUT_DR, OUT_COUNT };

enum { PAD_OFF, PAD_LEFT_STICK, PAD_RIGHT_STICK, PAD_DPAD,
       PAD_TOUCH, PAD_TOUCH_HALF, PAD_MODE_COUNT };   // the last two: PS5 touchpad
enum { START_LAST, START_XBOX, START_SWITCH, START_PS5, START_STEAM, START_MOUSE, START_COUNT };
enum { HAPTICS_MEDIUM, HAPTICS_OFF, HAPTICS_LIGHT, HAPTICS_STRONG, HAPTICS_COUNT };
enum { RSTICK_POINTER, RSTICK_SCROLL, RSTICK_ARROWS, RSTICK_OFF, RSTICK_COUNT };    // mouse mode
enum { PROFILE_XBOX, PROFILE_SWITCH, PROFILE_PS5, PROFILE_COUNT };
enum { INV_PITCH = 1, INV_YAW = 2, INV_ROLL = 4, INV_LSTICK_Y = 8, INV_RSTICK_Y = 16, INV_FLAGS = 31 };

typedef struct __attribute__((packed)) {
    uint8_t map[SC2_MAP_SLOTS];
    uint8_t lpad_mode, rpad_mode;       // PAD_*
    uint8_t lpad_sens, rpad_sens;       // 10..200 %
    uint8_t lstick_dead, rstick_dead;   // 0..50 %
    uint8_t trigger_point;              // 1..100 % of travel (digital triggers)
    uint8_t rumble;                     // 0..200 %
    uint8_t gyro_pitch, gyro_yaw, gyro_roll; // 0..250 % (Switch and PS5)
    uint8_t invert;                     // INV_*
    uint8_t reserved[8];
} sc2_profile_t;

typedef struct __attribute__((packed)) {
    uint8_t version;                    // SC2_CFG_VERSION
    uint8_t start_mode;                 // START_*
    uint8_t idle_off;                   // minutes without use before the controller is turned off, 0 = never
    uint8_t mouse_speed, scroll_speed;  // 10..250 %, 0 = 100 %
    uint8_t scroll_flip;                // 1 = the page follows the thumb
    uint8_t mouse_rstick;               // RSTICK_*
    uint8_t pad_haptics;                // HAPTICS_*
    sc2_profile_t p[PROFILE_COUNT];
} sc2_cfg_t;
_Static_assert(sizeof(sc2_profile_t) == 48 && sizeof(sc2_cfg_t) == 152, "wire format");

extern sc2_cfg_t sc2_cfg;               // live settings
void sc2_cfg_defaults(sc2_cfg_t* c);
bool sc2_cfg_valid(const sc2_cfg_t* c);
// Bring stored settings of any known version up to date. False if unusable.
bool sc2_cfg_upgrade(sc2_cfg_t* out, const uint8_t* data, uint32_t len);

// flash (sc2_cfg_flash.c)
void sc2_cfg_load(void);
bool sc2_cfg_save(void);                // writes the live settings; true if verified

#endif
