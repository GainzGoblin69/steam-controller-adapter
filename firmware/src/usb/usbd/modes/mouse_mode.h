// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdint.h>
// Movement adds up until the computer collects it. Buttons: 1 left, 2 right.
void mouse_mode_input(int32_t dx, int32_t dy, int32_t wheel, uint8_t buttons);
