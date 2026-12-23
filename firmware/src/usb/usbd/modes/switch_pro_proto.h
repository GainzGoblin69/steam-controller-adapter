// switch_pro_proto.h - wired (USB) Nintendo Switch Pro Controller protocol
// SPDX-License-Identifier: MIT
//
// Hardware-independent so it can be unit-tested on a PC. Protocol behaviour and
// SPI tables follow GP2040-CE's Switch Pro driver (MIT, (c) 2021 Jason Skuby,
// (c) 2024 OpenStickCommunity) and Pico-DualSense-Switch-Bridge (MIT,
// (c) 2026 awalol). Rumble amplitude decoding follows the latter.
#ifndef SWITCH_PRO_PROTO_H
#define SWITCH_PRO_PROTO_H

#include <stdint.h>
#include <stdbool.h>

#define SWPRO_REPORT_SIZE 64

typedef struct {
    uint32_t buttons;            // JP_BUTTON_*
    uint8_t  lx, ly, rx, ry;     // 0..255, 128 centre, 0 = up/left
    bool     zl, zr;
    uint8_t  battery;            // 0..100, 0 = unknown
    bool     charging;
} swpro_state_t;

void swpro_init(const uint8_t mac[6]);           // mac[0] = first (OUI) byte
void swpro_set_state(const swpro_state_t* s);
// One motion sample in the SDL frame (X=pitch/right, Y=yaw/up, Z=roll/to user).
void swpro_add_motion(const int16_t accel[3], const int16_t gyro[3],
                      uint16_t accel_range_mg, uint16_t gyro_range_dps);
// Host OUT report including its report ID at data[0].
void swpro_handle_output(const uint8_t* data, uint16_t len, uint32_t now_ms);
// Next IN report including report ID. False = nothing to send.
bool swpro_next_report(uint32_t now_ms, uint8_t out[SWPRO_REPORT_SIZE]);
// Latest rumble (0..255 per side), after stale-command expiry.
void swpro_get_rumble(uint32_t now_ms, uint8_t* left, uint8_t* right);
uint8_t swpro_player_leds(void);

#endif
