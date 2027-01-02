// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdint.h>
enum { MOUSE_LEFT = 1, MOUSE_RIGHT = 2, MOUSE_BACK = 8 };
enum { KEY_LEFT = 1, KEY_RIGHT = 2, KEY_UP = 4, KEY_DOWN = 8 };
typedef struct {
    int32_t dx, dy, wheel;      // adds up until the computer collects it
    int32_t volume;             // steps, + = louder; adds up too
    int32_t play;               // presses of play/pause
    uint8_t buttons, keys;      // MOUSE_* and KEY_* held right now
} mouse_input_t;
void mouse_mode_input(const mouse_input_t* in);
