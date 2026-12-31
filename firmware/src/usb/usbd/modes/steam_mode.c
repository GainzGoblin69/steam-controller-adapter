// steam_mode.c - pass the attached Steam Controller through to the computer
// SPDX-License-Identifier: Apache-2.0
//
// The computer sees a wired Steam Controller (28DE:1302). Its report descriptor
// is copied from the attached controller at run time, and every report travels
// unchanged in both directions, so Steam talks to the real controller. A puck has
// one interface per paired controller, each with that same descriptor, so the one
// in use is presented as the wired controller.
#include "../usbd_mode.h"
#include "device/usbd_pvt.h"
#include "device/dcd.h"
#include "platform/platform.h"
#include "steam_mode.h"
#include "usb/usbh/hid/devices/vendors/valve/sc2_map.h"
#include "tusb.h"
#include <string.h>

#define EP_IN       0x81
#define EP_OUT      0x01
#define PKT         64
#define QUEUE       8          // input reports waiting for the computer
#define OFF_MS      5000       // no controller data for this long = switched off
#define NUDGE_MS    1000
#define ANSWER_MS   500        // give up on an unanswered request

// ---- attached controller ----
static uint8_t  rdesc[1024];            // its HID report descriptor
static uint16_t rdesc_len;
static uint8_t  rdesc_dev;
static bool     rdesc_native;           // it describes the native state report
static uint8_t  dev;                    // address and interface in use; 0 = none
static uint8_t  inst;
static uint32_t native_ms, nudge_ms;
static uint8_t  nudge_inst;
static bool     online, was_reset;
static bool     masked;                 // hide buttons until the mode combo is let go

// ---- to the computer ----
static uint8_t  q[QUEUE][PKT], qlen[QUEUE], qhead, qcount;
static uint8_t  in_buf[PKT] __attribute__((aligned(4)));
static uint8_t  out_buf[PKT] __attribute__((aligned(4)));
static uint8_t  out_len;
static bool     opened;

// ---- control requests, one at a time ----
static uint8_t  ctl[128] __attribute__((aligned(4)));       // the computer's side
static uint8_t  up[128] __attribute__((aligned(4)));        // the controller's side
static tusb_control_request_t held;     // answered later, from the task
static bool     holding;
static bool     set_ready;              // ctl holds data for the controller
static uint8_t  set_id, set_type; static uint16_t set_len;
static enum { UP_IDLE, UP_BUSY, UP_GET, UP_DONE, UP_FAILED } up_state;
static uint16_t up_len;
static uint32_t up_ms, req_ms, out_ms;
static bool     stale;                  // the running GET belongs to a cancelled request

static uint32_t now_ms(void) { uint32_t t = platform_time_ms(); return t ? t : 1; }

static void up_done(tuh_xfer_t* x)
{
    if (up_state == UP_GET) { up_len = (uint16_t)x->actual_len; up_state = x->result == XFER_RESULT_SUCCESS ? UP_DONE : UP_FAILED; }
    else up_state = UP_IDLE;
}

static bool up_start(uint8_t i, bool get, uint8_t type, uint8_t id, uint16_t len)
{
    tuh_itf_info_t info;
    if (up_state != UP_IDLE || !tuh_hid_itf_get_info(dev ? dev : rdesc_dev, i, &info)) return false;
    tusb_control_request_t r = {
        .bmRequestType = get ? 0xA1 : 0x21, .bRequest = get ? HID_REQ_CONTROL_GET_REPORT : HID_REQ_CONTROL_SET_REPORT,
        .wValue = tu_htole16((uint16_t)(type << 8 | id)), .wIndex = tu_htole16(info.desc.bInterfaceNumber), .wLength = tu_htole16(len),
    };
    tuh_xfer_t x = { .daddr = dev ? dev : rdesc_dev, .ep_addr = 0, .setup = &r, .buffer = up, .complete_cb = up_done };
    up_state = get ? UP_GET : UP_BUSY;
    if (!tuh_control_xfer(&x)) { up_state = UP_IDLE; return false; }
    up_ms = now_ms();
    return true;
}

static void go_offline(void)
{
    dev = 0; qhead = qcount = 0; out_len = 0; set_ready = holding = false;
    if (up_state == UP_DONE || up_state == UP_FAILED) up_state = UP_IDLE;
    if (online) { online = false; tud_disconnect(); }
}

// Called for every HID interface as it is set up.
void steam_mode_mount(uint8_t d, uint8_t i, const uint8_t* desc, uint16_t len)
{
    uint16_t vid = 0, pid = 0;
    (void)i;
    if (!tuh_vid_pid_get(d, &vid, &pid) || vid != 0x28DE || (pid != 0x1302 && pid != 0x1304)) return;
    if (!len || len > sizeof(rdesc)) return;
    bool native = false;
    for (uint16_t k = 0; k + 1 < len; k++) if (desc[k] == 0x85 && (desc[k + 1] == 0x42 || desc[k + 1] == 0x45)) native = true;
    if (rdesc_dev == d && (rdesc_native || (!native && len <= rdesc_len))) return;
    memcpy(rdesc, desc, len);
    rdesc_len = len; rdesc_dev = d; rdesc_native = native;
}

void steam_mode_unmount(uint8_t d)
{
    if (d != rdesc_dev) return;
    go_offline();
    rdesc_dev = 0; rdesc_len = 0; rdesc_native = false; up_state = UP_IDLE;
}

// Every report from the controller, with its ID in front.
void steam_mode_input(uint8_t d, uint8_t i, const uint8_t* r, uint16_t len)
{
    if (!len || len > PKT || d != rdesc_dev) return;
    const bool native = r[0] == 0x42 || r[0] == 0x45 || r[0] == 0x47;
    if (native && len >= 6) {
        if (dev && i != inst && now_ms() - native_ms > 2000) go_offline();   // another controller took over
        if (!dev) { dev = d; inst = i; masked = true; }
        if (i == inst) native_ms = now_ms();
    }
    if (!dev || i != inst) return;
    if ((r[0] == 0x46 || r[0] == 0x79) && len >= 2 && r[1] == 1) { go_offline(); return; }   // switched off
    if (!opened) return;
    if (qcount == QUEUE) { qhead = (qhead + 1) % QUEUE; qcount--; }
    uint8_t* b = q[(qhead + qcount) % QUEUE];
    memcpy(b, r, len);
    if (native && len >= 6) {
        // Keep the mode combo from reaching Steam.
        const uint32_t v = (uint32_t)r[2] | (uint32_t)r[3] << 8 | (uint32_t)r[4] << 16;
        const uint32_t backs = 0x080 | 0x100 | 0x20000 | 0x40000, combo = backs | 0x1000F;
        if ((v & backs) == backs) masked = true;
        else if (!(v & combo)) masked = false;
        if (masked) { b[2] = b[3] = 0; b[4] &= 0xF0; }
    }
    qlen[(qhead + qcount) % QUEUE] = (uint8_t)len;
    qcount++;
}

// Firmware updates would reboot the controller into a device this can't relay.
static bool blocked(const uint8_t* p, uint16_t n)
{ const uint8_t cmd = n > 1 && p[0] == 1 ? p[1] : n ? p[0] : 0; return cmd == 0x90 || cmd == 0x95; }

static void stall(void) { holding = false; dcd_edpt_stall(0, 0x00); dcd_edpt_stall(0, 0x80); }

static void control_task(void)
{
    const uint32_t now = now_ms();
    if ((up_state == UP_BUSY || up_state == UP_GET) && now - up_ms > ANSWER_MS) {
        const uint8_t d = dev ? dev : rdesc_dev;
        tuh_edpt_abort_xfer(d, 0x00);
        up_state = up_state == UP_GET ? UP_FAILED : UP_IDLE;
    }
    if (set_ready && up_state == UP_IDLE) {
        memcpy(up, ctl, set_len);
        if (blocked(up, set_len) || up_start(inst, false, set_type, set_id, set_len)) set_ready = false;
    }
    if (up_state == UP_DONE || up_state == UP_FAILED) {
        const bool ok = up_state == UP_DONE;
        up_state = UP_IDLE;
        if (stale) stale = false;
        else if (holding && held.bRequest == HID_REQ_CONTROL_GET_REPORT) {
            if (!ok) stall();
            else { holding = false; memcpy(ctl, up, up_len); tud_control_xfer(0, &held, ctl, up_len); }
        }
    }
    if (now - req_ms > 2 * ANSWER_MS) {         // never leave the computer hanging
        set_ready = false;
        if (holding) { stall(); return; }
    }
    if (!holding || set_ready || up_state != UP_IDLE) return;
    if (held.bRequest == HID_REQ_CONTROL_SET_REPORT) {
        holding = false; tud_control_xfer(0, &held, ctl, held.wLength);
    } else up_start(inst, true, held.wValue >> 8, (uint8_t)held.wValue, held.wLength);
}

static void init(void) { masked = true; }

static void task(void)
{
    const uint32_t now = now_ms();
    if (!was_reset) { was_reset = true; tud_disconnect(); }     // nothing to show until a controller is here
    if (dev && now - native_ms > OFF_MS) go_offline();
    if (dev && !online && rdesc_len) { online = true; tud_connect(); }

    // Ask for native reports only while there are none: without them the mode
    // combo can't be seen. While Steam keeps them coming, stay out of its way.
    if (rdesc_dev && now - nudge_ms >= NUDGE_MS / 4 && (!dev || now - native_ms > NUDGE_MS) && up_state == UP_IDLE && !holding && !set_ready) {
        static bool form;
        uint8_t i = inst;
        tuh_itf_info_t info;
        if (!dev) {
            for (int n = 0; n < CFG_TUH_HID; n++) {
                nudge_inst = (nudge_inst + 1) % CFG_TUH_HID;
                if (!nudge_inst) form = !form;
                if (tuh_hid_mounted(rdesc_dev, nudge_inst) && tuh_hid_interface_protocol(rdesc_dev, nudge_inst) == HID_ITF_PROTOCOL_NONE) break;
            }
            i = nudge_inst;
        } else form = !form;
        if (tuh_hid_itf_get_info(rdesc_dev, i, &info)) {
            static const uint8_t cmd[] = { 0x01, 0x87, 0x03, 0x09, 0x00, 0x00 };    // desktop mode off
            memset(up, 0, PKT);
            memcpy(up, form ? cmd : cmd + 1, form ? 6 : 5);
            up_start(i, false, HID_REPORT_TYPE_FEATURE, form ? 1 : 0, PKT);
        }
        nudge_ms = now;
    }
    if (!dev) return;
    control_task();
    if (out_len && (tuh_hid_send_report(dev, inst, 0, out_buf, out_len) || now - out_ms > 100)) {
        out_len = 0;
        if (opened) usbd_edpt_xfer(0, EP_OUT, out_buf, PKT);
    }
    if (opened && qcount && !usbd_edpt_busy(0, EP_IN)) {
        memcpy(in_buf, q[qhead], qlen[qhead]);
        if (usbd_edpt_xfer(0, EP_IN, in_buf, qlen[qhead])) { qhead = (qhead + 1) % QUEUE; qcount--; }
    }
}

// ---- descriptors ----
static const tusb_desc_device_t dev_desc = {
    .bLength = sizeof(tusb_desc_device_t), .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200, .bMaxPacketSize0 = 64,
    .idVendor = 0x28DE, .idProduct = 0x1302, .bcdDevice = 0x0200,
    .iManufacturer = 1, .iProduct = 2, .iSerialNumber = 3, .bNumConfigurations = 1,
};
static uint8_t cfg_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, TUD_CONFIG_DESC_LEN + TUD_HID_INOUT_DESC_LEN, 0, 500),
    9, TUSB_DESC_INTERFACE, 0, 0, 2, TUSB_CLASS_HID, 0, 0, 0,
    9, HID_DESC_TYPE_HID, U16_TO_U8S_LE(0x0111), 0, 1, HID_DESC_TYPE_REPORT, 0, 0,
    7, TUSB_DESC_ENDPOINT, EP_IN, TUSB_XFER_INTERRUPT, U16_TO_U8S_LE(PKT), 1,
    7, TUSB_DESC_ENDPOINT, EP_OUT, TUSB_XFER_INTERRUPT, U16_TO_U8S_LE(PKT), 1,
};
static const uint8_t* get_dev(void) { return (const uint8_t*)&dev_desc; }
static const uint8_t* get_cfg(void) { cfg_desc[25] = (uint8_t)rdesc_len; cfg_desc[26] = (uint8_t)(rdesc_len >> 8); return cfg_desc; }

// ---- class driver ----
static void drv_init(void) {}
static bool drv_deinit(void) { return true; }
static void drv_reset(uint8_t rhport) { (void)rhport; opened = holding = set_ready = false; qhead = qcount = 0; out_len = 0; }
static uint16_t drv_open(uint8_t rhport, tusb_desc_interface_t const* d, uint16_t max)
{
    if (d->bInterfaceClass != TUSB_CLASS_HID || max < 32) return 0;
    const uint8_t* p = (const uint8_t*)d;
    TU_ASSERT(usbd_edpt_open(rhport, (tusb_desc_endpoint_t const*)(p + 18)), 0);
    TU_ASSERT(usbd_edpt_open(rhport, (tusb_desc_endpoint_t const*)(p + 25)), 0);
    opened = true;
    usbd_edpt_xfer(rhport, EP_OUT, out_buf, PKT);
    return 32;
}
static bool drv_ctl(uint8_t rhport, uint8_t stage, tusb_control_request_t const* r)
{
    if (r->bmRequestType_bit.type == TUSB_REQ_TYPE_STANDARD) {
        if (stage != CONTROL_STAGE_SETUP) return true;
        holding = false;
        if (r->bRequest != TUSB_REQ_GET_DESCRIPTOR) return false;
        if (r->wValue >> 8 == HID_DESC_TYPE_REPORT) return tud_control_xfer(rhport, r, rdesc, rdesc_len);
        if (r->wValue >> 8 == HID_DESC_TYPE_HID) return tud_control_xfer(rhport, r, &cfg_desc[18], 9);
        return false;
    }
    if (r->bmRequestType_bit.type != TUSB_REQ_TYPE_CLASS) return false;
    if (stage == CONTROL_STAGE_DATA && r->bRequest == HID_REQ_CONTROL_SET_REPORT) {
        set_type = r->wValue >> 8; set_id = (uint8_t)r->wValue; set_len = r->wLength;
        set_ready = true; req_ms = now_ms();    // passed on by the task
        return true;
    }
    if (stage != CONTROL_STAGE_SETUP) return true;
    holding = false;                            // a new request cancels an old one
    static uint8_t idle, protocol = 1;
    switch (r->bRequest) {
    case HID_REQ_CONTROL_SET_IDLE:     idle = r->wValue >> 8; return tud_control_status(rhport, r);
    case HID_REQ_CONTROL_GET_IDLE:     return tud_control_xfer(rhport, r, &idle, 1);
    case HID_REQ_CONTROL_SET_PROTOCOL: protocol = (uint8_t)r->wValue; return tud_control_status(rhport, r);
    case HID_REQ_CONTROL_GET_PROTOCOL: return tud_control_xfer(rhport, r, &protocol, 1);
    case HID_REQ_CONTROL_SET_REPORT:
    case HID_REQ_CONTROL_GET_REPORT:
        if (!r->wLength || r->wLength > sizeof(ctl) || !dev) return false;
        if (up_state == UP_GET || up_state == UP_DONE || up_state == UP_FAILED) stale = true;
        held = *r; holding = true; req_ms = now_ms();              // the computer waits until the task answers
        return true;
    }
    return false;
}
static bool drv_xfer(uint8_t rhport, uint8_t ep, xfer_result_t res, uint32_t n)
{
    if (ep != EP_OUT) return true;
    if (res == XFER_RESULT_SUCCESS && n) { out_len = (uint8_t)n; out_ms = now_ms(); }   // re-armed once sent on
    else usbd_edpt_xfer(rhport, EP_OUT, out_buf, PKT);
    return true;
}
static const usbd_class_driver_t driver = {
    .name = "STEAM", .init = drv_init, .deinit = drv_deinit, .reset = drv_reset, .open = drv_open,
    .control_xfer_cb = drv_ctl, .xfer_cb = drv_xfer,
};
static const usbd_class_driver_t* get_driver(void) { return &driver; }

const usbd_mode_t steam_mode = {
    .name = "Steam", .mode = USB_OUTPUT_MODE_STEAM,
    .get_device_descriptor = get_dev, .get_config_descriptor = get_cfg,
    .init = init, .get_class_driver = get_driver, .task = task,
};
