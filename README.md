# Steam Controller adapter for Switch 2 and PC

Firmware for the Adafruit Feather RP2040 with USB Host (#5723) that lets the 2026 Steam Controller act as:

- a **wired Switch Pro Controller**, with motion and rumble
- an **Xbox 360 controller** on Windows, without Steam
- a **PS5 controller** (DualSense) on Windows, with motion, touchpad and rumble, for PC games that support one
- **itself**, passed through to Steam
- a **mouse**, using the trackpads

A companion web app changes the buttons, sticks, trackpads, motion and rumble from an Android phone or a
computer. It works offline after the first visit.

**App: https://gainzgoblin69.github.io/steam-controller-adapter/**

> **Status: early.** Installing, changing modes and connecting to a Switch 2 and Steam have worked on real hardware. The rest has
> been tested in an emulator.

## First install

**From a computer:** hold **BOOT** on the Feather while plugging it in, then drag
[`firmware.uf2`](docs/firmware/firmware.uf2) onto the `RPI-RP2` drive. The drive disappears when it is done.

**From an Android phone:** hold **BOOT** while plugging it into the phone, open the app in Chrome and tap
**Install firmware**. This button can't install on Windows, which has no driver for the chip's update connection.

## Use

Plug the controller's puck into the Feather, and the Feather into the Switch 2 dock or PC.

| Hold all four back buttons and | Light | |
|---|---|---|
| Y | red | Switch |
| X | green | PC as Xbox controller |
| B | blue | PC as PS5 controller |
| A | white | Steam Controller, for use with Steam |
| D-pad down | yellow | Mouse |
| D-pad up | blue-green | Setup, for the app |

Don't hold the four back buttons with the Steam button: that is the controller's own Backpack mode, which turns it off.
Hold the same buttons again to wake it.

The BOOT button also works: press twice to step through Xbox, Switch, PS5, Steam and mouse, three times for setup, or hold two seconds
for a basic Switch controller without motion or rumble (pink).

On the Switch 2, turn on **System Settings > Controllers & Accessories > Nintendo Switch Pro Controller
Wired Communication**.

## PS5 mode on a PC

The two trackpads act as the left and right halves of the PS5 touchpad, and pressing one presses the touchpad.
Games can send vibration either as simple rumble or as sound to the controller; both work, and sound is turned
into plain rumble. If a game is started through Steam, turn off Steam Input for it so that the game sees the
PS5 controller itself.

There are no adaptive triggers, light bar, speaker, microphone or headphone jack. Windows may list the adapter
as a sound device and switch to it; if game audio goes missing, choose your usual speakers again. This mode
does not work on a PS5 console, which only accepts licensed controllers.

## Steam mode

The controller is passed through unchanged and appears as a wired Steam Controller, so Steam Input, its settings and
haptics are used instead of this app's. The adapter shows up in Windows only while the controller is on. Two differences
from plugging it in directly: it doesn't work as a mouse when Steam is closed, because the adapter keeps listening for
the button combinations, and controller firmware updates are blocked. Connect the controller to the PC directly for those.

## Mouse mode

| Control | Action |
|---|---|
| Right trackpad | Move the pointer |
| Left trackpad | Scroll |
| Right trigger, left trigger | Left click, right click |
| B | Back |
| Left stick up and down | Volume |
| D-pad left and right | Scrub through a video: taps the arrow keys, faster the longer you hold |
| D-pad up or down | Play or pause |
| Right stick | Move the pointer slowly, scroll, arrow keys or nothing: choose under **Adapter** in the app |

The trackpads tick while you slide and scroll. In the game modes they click when pressed. The strength is under **Adapter**.

Hold a trigger while sliding to drag. Other buttons do nothing.

## Turning the controller off

Under **Adapter** in the app you can choose to have the controller turned off after 5 to 60 minutes without use, in any mode.
It is off by default and is skipped while the controller is plugged in by cable.

## Limits

The console sees an original Pro Controller, so there is no C button, amiibo or headphone audio. Rumble is
simplified. The back buttons act as copies of other buttons.

## Build

`firmware/build.sh` fetches Joypad OS at a fixed version, applies the changes, runs the tests and builds.
`python3 tools/release.py firmware/firmware.bin` puts the result in the app. To release a new version, raise
`SC2_FW_VERSION` in `firmware/src/apps/usb2usb/sc2_cfg.h` first.

See [NOTICE.md](NOTICE.md) for credits and licenses.
