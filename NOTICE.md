# Credits and licenses

This project is Apache-2.0 (see LICENSE), except where a file says otherwise. It is not affiliated with
Valve, Nintendo, Microsoft, Sony, Adafruit or the Joypad project.

| Part | License | Used for |
|---|---|---|
| [Joypad OS](https://github.com/joypad-ai/joypad-os) at `e9e5c87a` | Apache-2.0 | The base firmware. `firmware/joypad-os.patch` lists every change to its files |
| [GP2040-CE](https://github.com/OpenStickCommunity/GP2040-CE) | MIT | Wired Pro Controller behaviour and descriptors |
| [Pico-DualSense-Switch-Bridge](https://github.com/thsrhwk01/Pico-DualSense-Switch-Bridge) | MIT | Pro Controller calibration data and rumble decoding; PS5 controller USB layout |
| [libxsm3](https://github.com/InvoxiPlayGames/libxsm3) | LGPL-2.1-or-later | Xbox 360 console sign-in. Unmodified here; relink with `firmware/build.sh` |
| TinyUSB, tusb_xinput, Pico-PIO-USB | MIT | USB |
| Raspberry Pi Pico SDK | BSD-3-Clause | Chip support |
| mbed TLS | Apache-2.0 | Part of the base firmware |
| Atkinson Hyperlegible | SIL OFL 1.1 | App font (`docs/fonts/LICENSE`) |

Full texts are in `licenses/`. The Steam Controller report layout follows SDL (zlib license), and motion
behaviour was checked against notes in the OpenPuck project. No code was copied from either.
