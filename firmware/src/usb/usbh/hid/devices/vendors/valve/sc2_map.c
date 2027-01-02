// sc2_map.c - see sc2_map.h
// SPDX-License-Identifier: Apache-2.0
#include "sc2_map.h"
#include "core/buttons.h"
#include "usb/usbd/usbd.h"
#include "usb/usbd/modes/mouse_mode.h"
#include "apps/usb2usb/sc2_cfg.h"
#include <string.h>

#define MODE_HOLD_MS    600
#define PAD_FULL_SWIPE  20000   // of 65535 at 100 %: slide this far for full stick
#define PAD_DEADZONE    1500
#define DPAD_CLICK_DEAD 9000
#define MOUSE_UNITS     60      // pad travel per pixel at 100 %: about 1100 across the pad
#define SCROLL_UNITS    5000    // pad travel per wheel step at 100 %
#define MOUSE_STILL     48      // smaller changes are sensor noise
#define MOUSE_JUMP      16000   // in one report: a new touch, not a slide
#define CLICK_ON        90      // trigger travel of 255
#define CLICK_OFF       60
#define VOLUME_ON       60      // stick, of 127
#define STICK_DEAD      16
#define TICK_UNITS      3000    // pad travel between ticks
#define TICK_GAP_MS     14
#define POINTER_PPS     700     // right stick at full tilt, pixels a second at 100 %
#define SCROLL_PS       25      // and wheel steps a second

static uint8_t haptic[2];               // trackpad haptics waiting, left and right
sc2_live_t sc2_live = { .lx = 128, .ly = 128, .rx = 128, .ry = 128 };

// Controller bit -> SRC_*. (Bit names per SDL; its VIEW bit acts as Start.)
static const uint8_t bit_src[32] = {
    SRC_A, SRC_B, SRC_X, SRC_Y, SRC_QAM, SRC_R3, SRC_START, SRC_R4,
    SRC_R5, SRC_RB, SRC_DD, SRC_DR, SRC_DL, SRC_DU, SRC_BACK, SRC_L3,
    SRC_STEAM, SRC_L4, SRC_L5, SRC_LB, 0xff, 0xff, SRC_RPAD, SRC_RT,
    0xff, 0xff, SRC_LPAD, SRC_LT, SRC_RGRIP, SRC_LGRIP, 0xff, 0xff,
};
static const uint32_t out_btn[OUT_COUNT] = {
    0, JP_BUTTON_B1, JP_BUTTON_B2, JP_BUTTON_B3, JP_BUTTON_B4, JP_BUTTON_L1, JP_BUTTON_R1,
    JP_BUTTON_L2, JP_BUTTON_R2, JP_BUTTON_S1, JP_BUTTON_S2, JP_BUTTON_L3, JP_BUTTON_R3,
    JP_BUTTON_A1, JP_BUTTON_A2, JP_BUTTON_DU, JP_BUTTON_DD, JP_BUTTON_DL, JP_BUTTON_DR,
};
#define S(n) (1u << (n))
#define PADDLES (S(SRC_L4) | S(SRC_R4) | S(SRC_L5) | S(SRC_R5))

static int s_request = -1;
int sc2_map_take_mode_request(void) { int r = s_request; s_request = -1; return r; }

static const sc2_profile_t* profile(int mode)
{ return &sc2_cfg.p[mode == USB_OUTPUT_MODE_XINPUT ? PROFILE_XBOX
                  : mode == USB_OUTPUT_MODE_DUALSENSE ? PROFILE_PS5 : PROFILE_SWITCH]; }

uint8_t sc2_map_rumble(uint8_t v, int mode)
{ if (mode == USB_OUTPUT_MODE_SETUP) return v;         // test buzz: app sends final strength
  uint32_t r = (uint32_t)v * profile(mode)->rumble / 100; return r > 255 ? 255 : (uint8_t)r; }

void sc2_map_disconnected(void)
{
    memset(&sc2_live, 0, sizeof(sc2_live));
    sc2_live.lx = sc2_live.ly = sc2_live.rx = sc2_live.ry = 128;
    haptic[0] = haptic[1] = 0;
    mouse_mode_input(&(mouse_input_t){0});  // never leave a mouse button held
}

static uint32_t isqrt(uint32_t v)
{ uint32_t r = 0, b = 1u << 30; while (b > v) b >>= 2;
  while (b) { if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; } return r; }

static uint8_t clamp_axis(int32_t d) { return (uint8_t)(128 + (d > 127 ? 127 : d < -127 ? -127 : d)); }

// Radial deadzone, rescaled so movement starts smoothly at its edge.
static void deadzone(uint8_t* x, uint8_t* y, uint8_t pct, bool inv_y)
{
    int32_t dx = *x - 128, dy = *y - 128;
    if (inv_y) dy = -dy;
    if (pct) {
        int32_t dead = 127 * 16 * pct / 100, m = (int32_t)isqrt((uint32_t)(dx * dx + dy * dy) * 256);
        if (m <= dead) dx = dy = 0;
        else {
            // new length / old length, both in 1/16 units
            int32_t want = (m - dead) * (127 * 16) / (127 * 16 - dead);
            dx = dx * want / m; dy = dy * want / m;
        }
    }
    *x = clamp_axis(dx); *y = clamp_axis(dy);
}

typedef struct { bool down, held; int32_t ox, oy; uint32_t dir; } pad_t;

static int32_t swipe_axis(int32_t d, uint8_t sens)
{
    int32_t a = d < 0 ? -d : d;
    if (a <= PAD_DEADZONE) return 0;
    a = (a - PAD_DEADZONE) * 127 / (PAD_FULL_SWIPE - PAD_DEADZONE) * sens / 100;
    if (a > 127) a = 127;
    return d < 0 ? -a : a;
}

// Returns D-pad buttons; *used = the click was spent on a direction.
static uint32_t pad_run(input_event_t* ev, pad_t* st, int i, uint8_t mode, uint8_t sens,
                        bool click, bool* used)
{
    int32_t x = ev->touch[i].x, y = ev->touch[i].y;
    if ((mode == PAD_LEFT_STICK || mode == PAD_RIGHT_STICK) && ev->touch[i].active) {
        // Slide from wherever the thumb lands, so resting it does nothing.
        if (!st->down) { st->down = true; st->ox = x; st->oy = y; }
        int32_t sx = swipe_axis(x - st->ox, sens), sy = swipe_axis(y - st->oy, sens);
        uint8_t* ax = &ev->analog[mode == PAD_LEFT_STICK ? ANALOG_LX : ANALOG_RX];
        int32_t cx = ax[0] - 128, cy = ax[1] - 128;
        if (sx * sx + sy * sy > cx * cx + cy * cy) { ax[0] = (uint8_t)(128 + sx); ax[1] = (uint8_t)(128 + sy); }
    }
    if (!ev->touch[i].active) st->down = false;
    if (mode != PAD_DPAD || !click) { st->held = false; return 0; }
    if (!st->held) {                                    // direction fixed for the press
        st->held = true; st->dir = 0;
        x -= 32768; y -= 32768;
        int32_t a = x < 0 ? -x : x, b = y < 0 ? -y : y;
        if (a > DPAD_CLICK_DEAD && a * 2 > b) st->dir |= x < 0 ? JP_BUTTON_DL : JP_BUTTON_DR;
        if (b > DPAD_CLICK_DEAD && b * 2 > a) st->dir |= y < 0 ? JP_BUTTON_DU : JP_BUTTON_DD;
    }
    *used = st->dir != 0;                               // centre press = normal button
    return st->dir;
}

// Steam pads -> the PS5 controller's one touchpad. The first thumb down is always
// finger 1, because many games only read that one, and a finger keeps its slot
// until it lifts.
static void touchpad(input_event_t* ev, const sc2_profile_t* p)
{
    static int8_t slot[2] = { -1, -1 };                 // which pad each finger is
    const uint8_t m[2] = { p->lpad_mode, p->rpad_mode };
    uint16_t x[2], y[2]; bool on[2];
    for (int i = 0; i < 2; i++) {
        on[i] = ev->touch[i].active && (m[i] == PAD_TOUCH || m[i] == PAD_TOUCH_HALF);
        x[i] = ev->touch[i].x; y[i] = ev->touch[i].y;
        if (m[i] == PAD_TOUCH_HALF) x[i] = (uint16_t)(x[i] / 2 + (i ? 32768 : 0));
    }
    for (int f = 0; f < 2; f++) if (slot[f] >= 0 && !on[slot[f]]) slot[f] = -1;
    for (int i = 0; i < 2; i++) if (on[i] && slot[0] != i && slot[1] != i) slot[slot[0] < 0 ? 0 : 1] = (int8_t)i;
    for (int f = 0; f < 2; f++) {
        ev->touch[f].active = slot[f] >= 0;
        if (slot[f] >= 0) { ev->touch[f].x = x[slot[f]]; ev->touch[f].y = y[slot[f]]; }
    }
    ev->has_touch = true;
}

// ---- mouse: right pad moves, left pad scrolls, right trigger left-clicks ----
typedef struct { bool down; int32_t x, y, rx, ry; } slide_t;

// Movement since the last report in whole steps; what's left over is kept.
static void slide(slide_t* s, bool touched, int32_t x, int32_t y, int32_t speed, int32_t units, int32_t* ox, int32_t* oy)
{
    *ox = *oy = 0;
    const int32_t dx = x - s->x, dy = y - s->y, ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    if (!touched) { s->down = false; return; }
    if (!s->down || ax > MOUSE_JUMP || ay > MOUSE_JUMP) { *s = (slide_t){ true, x, y, 0, 0 }; return; }
    if (ax < MOUSE_STILL && ay < MOUSE_STILL) return;   // position kept, so slow slides still count
    s->x = x; s->y = y;
    s->rx += dx * speed; s->ry += dy * speed; units *= 100;
    *ox = s->rx / units; s->rx -= *ox * units;
    *oy = s->ry / units; s->ry -= *oy * units;
}

// ---- trackpad haptics ----
enum { HAPTIC_NONE, HAPTIC_TICK, HAPTIC_CLICK };
static void haptic_add(int side, uint8_t what) { if (what > haptic[side]) haptic[side] = what; }
bool sc2_map_haptic(uint8_t out[3])
{
    static const int8_t gain[HAPTICS_COUNT] = { [HAPTICS_MEDIUM] = -2, [HAPTICS_LIGHT] = -10, [HAPTICS_STRONG] = 4 };    // dB
    static uint8_t turn;                // both pads get their share
    if (sc2_cfg.pad_haptics == HAPTICS_OFF) { haptic[0] = haptic[1] = HAPTIC_NONE; return false; }
    if (!haptic[0] && !haptic[1]) return false;
    turn = haptic[!turn] ? !turn : turn;
    out[0] = turn; out[1] = haptic[turn];
    out[2] = (uint8_t)(gain[sc2_cfg.pad_haptics] + (haptic[turn] == HAPTIC_CLICK ? 4 : 0));
    return true;
}
void sc2_map_haptic_sent(uint8_t side) { haptic[side & 1] = HAPTIC_NONE; }

static int32_t iabs(int32_t v) { return v < 0 ? -v : v; }

static void mouse(const input_event_t* ev, uint32_t src, uint32_t now, bool off)
{
    static slide_t move, scroll;
    static uint8_t held, arrows, scrub;
    static uint32_t last, louder_ms, scrub_ms, tap_ms, tick_ms;
    static int32_t slid;
    static bool ready, again, play_held;
    static int32_t ax, ay, aw;              // parts of a step left over from the right stick
    mouse_input_t m = {0};
    // Just switched on by the combo: wait until its buttons are let go.
    if (!ready && !(src & (PADDLES | S(SRC_DU) | S(SRC_DD)))) ready = !off;
    if (off || !ready) { scrub = 0; play_held = true; move.down = scroll.down = false; held = arrows = 0; ax = ay = aw = 0; last = now; mouse_mode_input(&m); return; }

    const int32_t ms = sc2_cfg.mouse_speed ? sc2_cfg.mouse_speed : 100, ss = sc2_cfg.scroll_speed ? sc2_cfg.scroll_speed : 100;
    const int32_t dt = now - last > 20 ? 20 : (int32_t)(now - last);
    last = now;
    int32_t sx, sy;
    const slide_t was = move;
    slide(&move, ev->touch[1].active, ev->touch[1].x, ev->touch[1].y, ms, MOUSE_UNITS, &m.dx, &m.dy);
    if (!was.down || !move.down) slid = 0;
    else if (iabs(move.x - was.x) <= MOUSE_JUMP && iabs(move.y - was.y) <= MOUSE_JUMP) {
        const int32_t x = iabs(move.x - was.x), y = iabs(move.y - was.y);
        slid += x > y ? x + y / 2 : y + x / 2;
        if (slid >= TICK_UNITS && now - tick_ms >= TICK_GAP_MS) { slid = 0; tick_ms = now; haptic_add(1, HAPTIC_TICK); }
    }
    slide(&scroll, ev->touch[0].active, ev->touch[0].x, ev->touch[0].y, ss, SCROLL_UNITS, &sx, &sy);
    if (sy) haptic_add(0, HAPTIC_TICK);             // one per wheel step
    m.wheel = sc2_cfg.scroll_flip ? sy : -sy;       // thumb up = wheel up, unless the page should follow it

    // Triggers click; B goes back.
    const uint8_t pull[2] = { ev->analog[ANALOG_R2], ev->analog[ANALOG_L2] };
    for (int i = 0; i < 2; i++) {
        if ((src & (i ? S(SRC_LT) : S(SRC_RT))) || pull[i] >= CLICK_ON) held |= (uint8_t)(1 << i);
        else if (pull[i] < CLICK_OFF) held &= (uint8_t)~(1 << i);
    }
    m.buttons = held | (src & S(SRC_B) ? MOUSE_BACK : 0);

    // D-pad up or down: play/pause.
    const bool play = src & (S(SRC_DU) | S(SRC_DD));
    if (play && !play_held) m.play = 1;
    play_held = play;

    // D-pad left and right: scrub with arrow-key taps, which video players step by.
    // Held, the taps come steadily and speed up over three seconds. (The
    // computer's own key repeat would race through a video.)
    const uint8_t dir = src & S(SRC_DL) ? KEY_LEFT : src & S(SRC_DR) ? KEY_RIGHT : 0;
    if (dir != scrub) { scrub = dir; scrub_ms = tap_ms = now; again = false; }
    if (scrub) {
        const uint32_t h = now - scrub_ms, gap = !again ? 350 : h < 3000 ? 200 - h * 120 / 3000 : 80;
        if (now - tap_ms >= gap) { tap_ms = now; again = true; }
        if (now - tap_ms < 40) m.keys |= scrub;
    }

    // Left stick up and down: volume. One step at once, then faster the further it is pushed.
    const int32_t lx = ev->analog[ANALOG_LX] - 128, ly = ev->analog[ANALOG_LY] - 128;
    if (iabs(ly) < VOLUME_ON || iabs(ly) < iabs(lx)) louder_ms = 0;
    else {
        const int32_t n = iabs(ly) > 127 ? 127 : iabs(ly);
        const uint32_t gap = (uint32_t)(300 - (n - VOLUME_ON) * 220 / (127 - VOLUME_ON));
        if (!louder_ms || now - louder_ms >= gap) { m.volume = ly < 0 ? 1 : -1; louder_ms = now ? now : 1; }
    }

    // Right stick: whatever was chosen in the app.
    int32_t rx = ev->analog[ANALOG_RX] - 128, ry = ev->analog[ANALOG_RY] - 128;
    if (iabs(rx) < 6) rx = 0;       // straight stays straight
    if (iabs(ry) < 6) ry = 0;
    int32_t len = (int32_t)isqrt((uint32_t)(rx * rx + ry * ry)), n = (len > 127 ? 127 : len) - STICK_DEAD;
    if (n <= 0) { n = 0; len = 1; ax = ay = aw = 0; }
    const int32_t curve = n * n * 1000 / ((127 - STICK_DEAD) * (127 - STICK_DEAD));     // 0..1000, gentle near the middle
    if (sc2_cfg.mouse_rstick == RSTICK_POINTER) {
        ax += curve * POINTER_PPS / 1000 * rx / len * dt * ms; ay += curve * POINTER_PPS / 1000 * ry / len * dt * ms;
        const int32_t px = ax / 100000, py = ay / 100000;
        ax -= px * 100000; ay -= py * 100000; m.dx += px; m.dy += py;
    } else if (sc2_cfg.mouse_rstick == RSTICK_SCROLL) {
        aw -= curve * SCROLL_PS / 100 * ry / len * dt * ss;
        const int32_t w = aw / 1000000; aw -= w * 1000000; m.wheel += w;
    } else if (sc2_cfg.mouse_rstick == RSTICK_ARROWS) {
        const bool across = iabs(rx) > iabs(ry);
        const uint8_t to = across ? (rx < 0 ? KEY_LEFT : KEY_RIGHT) : (ry < 0 ? KEY_UP : KEY_DOWN);
        if (len > 80) arrows = to; else if (len < 55) arrows = 0;
        m.keys |= arrows;
    }
    if (sc2_cfg.mouse_rstick != RSTICK_ARROWS) arrows = 0;
    mouse_mode_input(&m);
}

static int16_t scale16(int16_t v, uint8_t pct, bool inv)
{ int32_t r = (int32_t)v * pct / 100; if (inv) r = -r; return r > 32767 ? 32767 : r < -32768 ? -32768 : (int16_t)r; }

void sc2_map_apply(input_event_t* ev, uint32_t raw, int mode, uint32_t now)
{
    static uint32_t combo_since;
    static bool combo_fired, chord;
    static pad_t lp, rp;

    uint32_t src = 0;
    for (int i = 0; i < 32; i++) if ((raw >> i & 1) && bit_src[i] != 0xff) src |= S(bit_src[i]);

    sc2_live = (sc2_live_t){
        .pressed = src,
        .lx = ev->analog[ANALOG_LX], .ly = ev->analog[ANALOG_LY],
        .rx = ev->analog[ANALOG_RX], .ry = ev->analog[ANALOG_RY],
        .lt = ev->analog[ANALOG_L2], .rt = ev->analog[ANALOG_R2],
        .flags = (uint8_t)(1 | (ev->touch[0].active ? 2 : 0) | (ev->touch[1].active ? 4 : 0)),
        .battery = ev->battery_level,
        .gyro = { ev->gyro[0], ev->gyro[1], ev->gyro[2] },
        .pad = { ev->touch[0].x, ev->touch[0].y, ev->touch[1].x, ev->touch[1].y },
    };

    // --- Mode change: all four back buttons + X (Xbox) / Y (Switch) / B (PS5) / A (Steam)
    //     / D-pad down (mouse) / D-pad up (setup).
    // Not the Steam button: with the back buttons it is the controller's own "backpack mode" (off).
    // Always the physical buttons, whatever they are mapped to.
    const uint32_t pick = src & (S(SRC_X) | S(SRC_Y) | S(SRC_B) | S(SRC_A) | S(SRC_DU) | S(SRC_DD));
    if ((src & PADDLES) == PADDLES) {
        chord = true;
        int want = pick == S(SRC_X) ? USB_OUTPUT_MODE_XINPUT
                 : pick == S(SRC_Y) ? USB_OUTPUT_MODE_SWITCH_PRO
                 : pick == S(SRC_B) ? USB_OUTPUT_MODE_DUALSENSE
                 : pick == S(SRC_A) ? USB_OUTPUT_MODE_STEAM
                 : pick == S(SRC_DD) ? USB_OUTPUT_MODE_MOUSE
                 : pick == S(SRC_DU) ? USB_OUTPUT_MODE_SETUP : -1;
        static int last_want = -1;
        if (want < 0 || want != last_want) { combo_since = now ? now : 1; }
        else if (!combo_fired && now - combo_since >= MODE_HOLD_MS) {
            combo_fired = true;
            if (want != mode) s_request = want;
        }
        last_want = want;
    } else combo_fired = false;
    // Swallow buttons until the whole chord is released, so letting go of it
    // can't press anything in the game.
    if (chord) {
        if (src & (PADDLES | S(SRC_X) | S(SRC_Y) | S(SRC_B) | S(SRC_A) | S(SRC_DU) | S(SRC_DD))) { if (mode == USB_OUTPUT_MODE_MOUSE) mouse(ev, 0, now, true); ev->buttons = 0; ev->touch[0].active = ev->touch[1].active = false; lp.down = rp.down = false; return; }
        chord = false;
    }
    if (mode == USB_OUTPUT_MODE_STEAM) return;   // passed through separately
    if (mode == USB_OUTPUT_MODE_MOUSE) { mouse(ev, src, now, false); return; }
    // The pads have no moving switch, so a press is only felt if it is played back.
    static uint32_t pads;
    const uint32_t pressed = src & (S(SRC_LPAD) | S(SRC_RPAD)) & ~pads;
    pads = src & (S(SRC_LPAD) | S(SRC_RPAD));
    if (pressed & S(SRC_LPAD)) haptic_add(0, HAPTIC_CLICK);
    if (pressed & S(SRC_RPAD)) haptic_add(1, HAPTIC_CLICK);
    if (mode == USB_OUTPUT_MODE_SETUP) return;   // shown in the app, sent nowhere

    const sc2_profile_t* p = profile(mode);
    const bool digital = mode == USB_OUTPUT_MODE_SWITCH || mode == USB_OUTPUT_MODE_SWITCH_PRO;
    deadzone(&ev->analog[ANALOG_LX], &ev->analog[ANALOG_LY], p->lstick_dead, p->invert & INV_LSTICK_Y);
    deadzone(&ev->analog[ANALOG_RX], &ev->analog[ANALOG_RY], p->rstick_dead, p->invert & INV_RSTICK_Y);

    bool lused = false, rused = false;
    uint32_t b = pad_run(ev, &lp, 0, p->lpad_mode, p->lpad_sens, src & S(SRC_LPAD), &lused)
               | pad_run(ev, &rp, 1, p->rpad_mode, p->rpad_sens, src & S(SRC_RPAD), &rused);
    if (mode == USB_OUTPUT_MODE_DUALSENSE) touchpad(ev, p);
    if (lused) src &= ~S(SRC_LPAD);
    if (rused) src &= ~S(SRC_RPAD);

    // Triggers: keep their travel when mapped to a trigger in Xbox mode,
    // otherwise they act as buttons past the chosen point.
    const uint8_t travel[2] = { ev->analog[ANALOG_L2], ev->analog[ANALOG_R2] };
    ev->analog[ANALOG_L2] = ev->analog[ANALOG_R2] = 0;
    for (int t = 0; t < 2; t++) {
        const int s = t ? SRC_RT : SRC_LT;
        const uint8_t o = p->map[s];
        const bool past = (uint32_t)travel[t] * 100 >= (uint32_t)p->trigger_point * 255 || (src & S(s));
        if (!digital && (o == OUT_L2 || o == OUT_R2)) {
            uint8_t* a = &ev->analog[o == OUT_L2 ? ANALOG_L2 : ANALOG_R2];
            if (travel[t] > *a) *a = travel[t];
            src &= ~S(s);
        } else if (past) src |= S(s);
    }

    for (int s = 0; s < SRC_COUNT; s++) if (src & S(s)) b |= out_btn[p->map[s]];
    if (b & JP_BUTTON_L2) ev->analog[ANALOG_L2] = 255;
    if (b & JP_BUTTON_R2) ev->analog[ANALOG_R2] = 255;
    ev->buttons = b;

    ev->gyro[0] = scale16(ev->gyro[0], p->gyro_pitch, p->invert & INV_PITCH);
    ev->gyro[1] = scale16(ev->gyro[1], p->gyro_yaw,   p->invert & INV_YAW);
    ev->gyro[2] = scale16(ev->gyro[2], p->gyro_roll,  p->invert & INV_ROLL);
}
