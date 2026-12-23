// ps5_pc_mode.c - wired PlayStation 5 controller for PC games
// SPDX-License-Identifier: MIT
//
// Wraps the base DualSense mode with what native PC games also look for: the
// controller's sound card (many games send vibration to it as audio, on channels
// 3 and 4), motion calibration and a serial number. USB layout follows
// Pico-DualSense-Switch-Bridge / DS5Dongle (MIT, (c) 2026 awalol).
// Not for a PS5 console: that needs Sony's authentication.
#include "../usbd_mode.h"
#include "../descriptors/dualsense_descriptors.h"
#include "device/usbd_pvt.h"
#include "platform/platform.h"
#include <string.h>

#define EP_SPK      0x01
#define EP_MIC      0x82
#define SPK_BYTES   392
#define HAPTIC_STALE_MS 60
#define HAPTIC_STEP_MS  12     // the controller's radio can't use updates faster

static const uint8_t cfg_desc[] = {
    0x09,0x02,0xe3,0x00,0x04,0x01,0x00,0xc0,0xfa,0x09,0x04,0x00,0x00,0x00,0x01,0x01,
    0x00,0x00,0x0a,0x24,0x01,0x00,0x01,0x49,0x00,0x02,0x01,0x02,0x0c,0x24,0x02,0x01,
    0x01,0x01,0x06,0x04,0x33,0x00,0x00,0x00,0x0c,0x24,0x06,0x02,0x01,0x01,0x03,0x00,
    0x00,0x00,0x00,0x00,0x09,0x24,0x03,0x03,0x01,0x03,0x04,0x02,0x00,0x0c,0x24,0x02,
    0x04,0x02,0x04,0x03,0x02,0x03,0x00,0x00,0x00,0x09,0x24,0x06,0x05,0x04,0x01,0x03,
    0x00,0x00,0x09,0x24,0x03,0x06,0x01,0x01,0x01,0x05,0x00,0x09,0x04,0x01,0x00,0x00,
    0x01,0x02,0x00,0x00,0x09,0x04,0x01,0x01,0x01,0x01,0x02,0x00,0x00,0x07,0x24,0x01,
    0x01,0x01,0x01,0x00,0x0b,0x24,0x02,0x01,0x04,0x02,0x10,0x01,0x80,0xbb,0x00,0x09,
    0x05,0x01,0x09,0x88,0x01,0x01,0x00,0x00,0x07,0x25,0x01,0x00,0x00,0x00,0x00,0x09,
    0x04,0x02,0x00,0x00,0x01,0x02,0x00,0x00,0x09,0x04,0x02,0x01,0x01,0x01,0x02,0x00,
    0x00,0x07,0x24,0x01,0x06,0x01,0x01,0x00,0x0b,0x24,0x02,0x01,0x02,0x02,0x10,0x01,
    0x80,0xbb,0x00,0x09,0x05,0x82,0x05,0xc4,0x00,0x01,0x00,0x00,0x07,0x25,0x01,0x00,
    0x00,0x00,0x00,0x09,0x04,0x03,0x00,0x02,0x03,0x00,0x00,0x00,0x09,0x21,0x11,0x01,
    0x00,0x01,0x22,0x41,0x01,0x07,0x05,0x84,0x03,0x40,0x00,0x04,0x07,0x05,0x03,0x03,
    0x40,0x00,0x04,
};
_Static_assert(sizeof(cfg_desc) == 227, "DualSense configuration");
#define SPK_ALT1_EP (&cfg_desc[127])
#define MIC_ALT1_EP (&cfg_desc[179])

static uint8_t  pcm[SPK_BYTES] __attribute__((aligned(4)));
static uint8_t  alt[3];
static int16_t  volume[2] = { 0, 0 };
static uint8_t  mute[2];
static uint8_t  ctl[4];
static uint32_t env[2];             // 24.8 fixed point peak envelope
static uint32_t pcm_ms;
static uint8_t  compat_l, compat_r;

// ---- vibration sound -> strength ----
// Channels 3/4 carry a waveform of a few hundred Hz. Follow its peaks: instant
// rise, ~16 ms fall, so bursts stay distinct.
void ps5_pc_haptics(const int16_t* s, uint32_t frames, uint32_t now)
{
    for (int c = 0; c < 2; c++) {
        uint32_t peak = 0;
        for (uint32_t i = 0; i < frames; i++) {
            int32_t v = s[i * 4 + 2 + c];
            if (v < 0) v = -v;
            if ((uint32_t)v > peak) peak = (uint32_t)v;
        }
        env[c] -= env[c] >> 4;
        if ((peak << 8) > env[c]) env[c] = peak << 8;
    }
    pcm_ms = now ? now : 1;
}

void ps5_pc_haptic_level(uint32_t now, uint8_t out[2])
{
    if (!pcm_ms || now - pcm_ms > HAPTIC_STALE_MS) { env[0] = env[1] = 0; }
    for (int c = 0; c < 2; c++) {
        uint32_t v = env[c] >> 8;                 // 0..32768
        v = v < 400 ? 0 : v * 3 / 2 / 128;        // ignore hiss, lift quiet effects
        out[c] = v > 255 ? 255 : (uint8_t)v;
    }
}

// ---- USB sound card (class driver for interfaces 0-2) ----
static void drv_init(void) {}
static bool drv_deinit(void) { return true; }
static void drv_reset(uint8_t rhport) { (void)rhport; memset(alt, 0, sizeof(alt)); env[0] = env[1] = 0; }

static uint16_t drv_open(uint8_t rhport, tusb_desc_interface_t const* d, uint16_t max)
{
    if (d->bInterfaceClass != TUSB_CLASS_AUDIO) return 0;
    const uint8_t n = d->bInterfaceNumber, *p = (const uint8_t*)d;
    uint16_t len = 0;                             // everything up to the next interface number
    while (len < max && !(p[len + 1] == TUSB_DESC_INTERFACE && p[len + 2] != n)) len += p[len];
    if (n == 1) TU_ASSERT(usbd_edpt_iso_alloc(rhport, EP_SPK, SPK_BYTES), 0);
    if (n == 2) TU_ASSERT(usbd_edpt_iso_alloc(rhport, EP_MIC, 196), 0);
    return len;
}

static bool set_alt(uint8_t rhport, uint8_t itf, uint8_t a)
{
    if (itf > 2 || a > (itf ? 1 : 0)) return false;
    alt[itf] = a;
    if (itf == 1 && a) {
        TU_VERIFY(usbd_edpt_iso_activate(rhport, (tusb_desc_endpoint_t const*)SPK_ALT1_EP));
        TU_VERIFY(usbd_edpt_xfer(rhport, EP_SPK, pcm, SPK_BYTES));
    }
    if (itf == 2 && a) TU_VERIFY(usbd_edpt_iso_activate(rhport, (tusb_desc_endpoint_t const*)MIC_ALT1_EP));
    return true;                                  // the microphone stays silent
}

static bool drv_ctl(uint8_t rhport, uint8_t stage, tusb_control_request_t const* r)
{
    const uint8_t itf = tu_u16_low(r->wIndex);
    if (r->bmRequestType_bit.type == TUSB_REQ_TYPE_STANDARD) {
        if (stage != CONTROL_STAGE_SETUP) return true;
        if (r->bRequest == TUSB_REQ_SET_INTERFACE)
            return set_alt(rhport, itf, (uint8_t)r->wValue) && tud_control_status(rhport, r);
        if (r->bRequest == TUSB_REQ_GET_INTERFACE && itf < 3)
            return tud_control_xfer(rhport, r, &alt[itf], 1);
        return false;
    }
    if (r->bmRequestType_bit.type != TUSB_REQ_TYPE_CLASS ||
        r->bmRequestType_bit.recipient != TUSB_REQ_RCPT_INTERFACE) return false;
    // Feature units 2 (speaker) and 5 (microphone): mute and volume.
    const uint8_t unit = tu_u16_high(r->wIndex), sel = tu_u16_high(r->wValue);
    if (unit != 2 && unit != 5) return false;
    const int u = unit == 5;
    if (r->bmRequestType_bit.direction == TUSB_DIR_OUT) {
        if (r->wLength > 2) return false;
        if (stage == CONTROL_STAGE_SETUP) return tud_control_xfer(rhport, r, ctl, r->wLength);
        if (stage == CONTROL_STAGE_DATA && r->bRequest == 0x01) {
            if (sel == 1) mute[u] = ctl[0];
            if (sel == 2) volume[u] = (int16_t)(ctl[0] | ctl[1] << 8);
        }
        return true;
    }
    if (stage != CONTROL_STAGE_SETUP) return true;
    if (sel == 1 && r->bRequest == 0x81) return tud_control_xfer(rhport, r, &mute[u], 1);
    if (sel != 2) return false;
    int16_t v;
    switch (r->bRequest) {
    case 0x81: v = volume[u]; break;
    case 0x82: v = u ? 0 : -100 * 256; break;
    case 0x83: v = u ? 0x3000 : 0; break;
    case 0x84: v = u ? 0x7A : 0x100; break;
    default: return false;
    }
    ctl[0] = (uint8_t)v; ctl[1] = (uint8_t)((uint16_t)v >> 8);
    return tud_control_xfer(rhport, r, ctl, 2);
}

static bool drv_xfer(uint8_t rhport, uint8_t ep, xfer_result_t res, uint32_t n)
{
    if (ep != EP_SPK) return true;
    if (res == XFER_RESULT_SUCCESS && n >= 8) ps5_pc_haptics((const int16_t*)pcm, n / 8, platform_time_ms());
    if (alt[1]) usbd_edpt_xfer(rhport, EP_SPK, pcm, SPK_BYTES);
    return true;
}

static const usbd_class_driver_t driver = {
    .name = "DS5AUDIO", .init = drv_init, .deinit = drv_deinit, .reset = drv_reset, .open = drv_open,
    .control_xfer_cb = drv_ctl, .xfer_cb = drv_xfer,
};

// ---- everything else defers to the base mode ----
static uint16_t get_report(uint8_t id, hid_report_type_t type, uint8_t* b, uint16_t n)
{
    if (type == HID_REPORT_TYPE_FEATURE) {
        if (id == 0x05) {   // motion calibration: no offsets, 16.384 counts per deg/s, 8192 per g
            static const int16_t cal[17] = { 0,0,0, 8847,-8847, 8847,-8847, 8847,-8847, 540,540,
                                             8192,-8192, 8192,-8192, 8192,-8192 };
            uint8_t r[40] = {0};
            for (int i = 0; i < 17; i++) { r[2*i] = (uint8_t)cal[i]; r[2*i+1] = (uint8_t)((uint16_t)cal[i] >> 8); }
            n = n < sizeof(r) ? n : sizeof(r); memcpy(b, r, n); return n;
        }
        if (id == 0x09) {   // controller address, unique per adapter
            uint8_t r[19] = {0}, uid[8] = {0};
            platform_get_unique_id(uid, sizeof(uid));
            memcpy(r, &uid[3], 5); r[5] = 0x02; r[6] = 0x08; r[7] = 0x25;
            n = n < sizeof(r) ? n : sizeof(r); memcpy(b, r, n); return n;
        }
        if (id == 0x22) { n = n < 63 ? n : 63; memset(b, 0, n); return n; }
    }
    return dualsense_mode.get_report(id, type, b, n);
}

static bool get_feedback(output_feedback_t* fb)
{
    static uint8_t last[2]; static uint32_t last_ms;
    uint32_t now = platform_time_ms();
    output_feedback_t base = {0};
    bool led = dualsense_mode.get_feedback(&base);
    if (led) { compat_l = base.rumble_left; compat_r = base.rumble_right; *fb = base; }
    uint8_t h[2];
    ps5_pc_haptic_level(now, h);
    uint8_t l = compat_l > h[0] ? compat_l : h[0], r = compat_r > h[1] ? compat_r : h[1];
    int dl = l - last[0], dr = r - last[1];
    bool stop = (!l && last[0]) || (!r && last[1]);
    bool moved = dl > 7 || dl < -7 || dr > 7 || dr < -7;
    if (!led && !stop && !(moved && now - last_ms >= HAPTIC_STEP_MS)) return false;
    last[0] = l; last[1] = r; last_ms = now;
    fb->rumble_left = l; fb->rumble_right = r; fb->dirty = true;
    return true;
}

static void init(void)
{ dualsense_mode.init(); env[0] = env[1] = 0; pcm_ms = 0; compat_l = compat_r = 0; }
static bool send_report(uint8_t p, const input_event_t* e, const profile_output_t* o, uint32_t b)
{ return dualsense_mode.send_report(p, e, o, b); }
static bool is_ready(void) { return tud_hid_ready(); }
static void handle_output(uint8_t id, const uint8_t* d, uint16_t n) { dualsense_mode.handle_output(id, d, n); }
static const uint8_t* get_dev(void) { return dualsense_mode.get_device_descriptor(); }
static const uint8_t* get_cfg(void) { return cfg_desc; }
static const uint8_t* get_rpt(void) { return dualsense_mode.get_report_descriptor(); }
static const usbd_class_driver_t* get_driver(void) { return &driver; }

const usbd_mode_t ps5_pc_mode = {
    .name = "PS5 controller", .mode = USB_OUTPUT_MODE_DUALSENSE,
    .get_device_descriptor = get_dev, .get_config_descriptor = get_cfg, .get_report_descriptor = get_rpt,
    .init = init, .send_report = send_report, .is_ready = is_ready, .handle_output = handle_output,
    .get_feedback = get_feedback, .get_report = get_report, .get_class_driver = get_driver,
};
