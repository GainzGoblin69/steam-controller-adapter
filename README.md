# Steam Controller adapter for Switch 2 and PC

Firmware for the Adafruit Feather RP2040 with USB Host (#5723) that lets the 2026 Steam Controller act as:

- a **wired Switch Pro Controller**, with motion and rumble
- an **Xbox 360 controller** on Windows, without Steam

A companion web app changes the buttons, sticks, trackpads, motion and rumble from an Android phone or a
computer. It works offline after the first visit.

**App: https://gainzgoblin69.github.io/steam-controller-adapter/**

> **Status: early.** The firmware and app have been tested together in an emulator, not yet on real hardware.

## First install

1. Hold **BOOT** on the Feather while plugging it into your phone (Chrome on Android) or computer (Chrome or Edge).
2. Open the app and tap **Install firmware**.

If that doesn't work, drag [`firmware.uf2`](docs/firmware/firmware.uf2) onto the `RPI-RP2` drive on a computer.

## Use

Plug the controller's puck into the Feather, and the Feather into the Switch 2 dock or PC.

| Hold all four back buttons and | Light | |
|---|---|---|
| Y | red | Switch |
| X | green | PC / Xbox |
| A | blue-green | Setup, for the app |

The BOOT button also works: press twice to swap Switch and PC, three times for setup, or hold two seconds
for a basic Switch controller without motion or rumble (pink).

On the Switch 2, turn on **System Settings > Controllers & Accessories > Nintendo Switch Pro Controller
Wired Communication**.

## Limits

The console sees an original Pro Controller, so there is no C button, amiibo or headphone audio. Rumble is
simplified. The back buttons act as copies of other buttons.

## Build

`firmware/build.sh` fetches Joypad OS at a fixed version, applies the changes, runs the tests and builds.
`python3 tools/release.py firmware/firmware.bin` puts the result in the app. To release a new version, raise
`SC2_FW_VERSION` in `firmware/src/apps/usb2usb/sc2_cfg.h` first.

See [NOTICE.md](NOTICE.md) for credits and licenses.
