// sc2_map.h - applies the user's settings to Steam Controller 2 input
// SPDX-License-Identifier: Apache-2.0
#ifndef SC2_MAP_H
#define SC2_MAP_H
#include "core/input_event.h"

// Live controller state for the setup app (little endian, packed).
typedef struct __attribute__((packed)) {
    uint32_t pressed;       // bit n = SRC_n
    uint8_t  lx, ly, rx, ry, lt, rt;
    uint8_t  flags;         // 1 connected, 2 left pad touched, 4 right pad touched
    uint8_t  battery;
    int16_t  gyro[3];       // pitch, yaw, roll; 2000 dps = 32768
    uint16_t pad[4];        // left x,y right x,y
} sc2_live_t;
_Static_assert(sizeof(sc2_live_t) == 26, "wire format");
extern sc2_live_t sc2_live;

// raw = the controller's 32-bit button field. Rewrites ev in place.
void sc2_map_apply(input_event_t* ev, uint32_t raw, int mode, uint32_t now_ms);
void sc2_map_disconnected(void);
// Mode asked for from the controller, once, or -1.
int sc2_map_take_mode_request(void);
// Trackpad tick or click waiting to be sent: {side, command, gain} of report 0x82.
// Call _sent once it went out.
bool sc2_map_haptic(uint8_t out[3]);
void sc2_map_haptic_sent(uint8_t side);
// Rumble strength for the current mode.
uint8_t sc2_map_rumble(uint8_t v, int mode);
#endif
