// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdint.h>
void steam_mode_mount(uint8_t dev, uint8_t inst, const uint8_t* report_desc, uint16_t len);
void steam_mode_unmount(uint8_t dev);
void steam_mode_input(uint8_t dev, uint8_t inst, const uint8_t* report, uint16_t len);
