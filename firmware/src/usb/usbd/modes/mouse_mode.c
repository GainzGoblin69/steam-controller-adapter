// mouse_mode.c - the controller as a plain USB mouse (see sc2_map.c for the pads)
// SPDX-License-Identifier: Apache-2.0
#include "../usbd_mode.h"
#include "device/usbd_pvt.h"
#include "mouse_mode.h"
#include "tusb.h"
#include <string.h>

#define EP_IN 0x81

static int32_t mouse_dx, mouse_dy, mouse_wheel, mouse_volume, mouse_play;
static uint8_t mouse_buttons, sent_buttons, mouse_keys, sent_keys;
static bool    mouse_open, media_down;          // a media key press still has to be let go
static uint8_t mouse_buf[16] __attribute__((aligned(4)));

enum { ID_MOUSE = 1, ID_KEYS, ID_MEDIA };
static const uint8_t mouse_rdesc[] = {
    0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x85, ID_MOUSE, 0x09, 0x01, 0xA1, 0x00,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x05, 0x15, 0x00, 0x25, 0x01, 0x95, 0x05, 0x75, 0x01, 0x81, 0x02,  // 5 buttons
    0x95, 0x01, 0x75, 0x03, 0x81, 0x01,
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x16, 0x01, 0x80, 0x26, 0xFF, 0x7F, 0x75, 0x10, 0x95, 0x02, 0x81, 0x06,  // X, Y
    0x09, 0x38, 0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x01, 0x81, 0x06,                          // wheel
    0xC0, 0xC0,
    TUD_HID_REPORT_DESC_KEYBOARD(HID_REPORT_ID(ID_KEYS)),
    TUD_HID_REPORT_DESC_CONSUMER(HID_REPORT_ID(ID_MEDIA)),
};
static const tusb_desc_device_t dev_desc = {
    .bLength = sizeof(tusb_desc_device_t), .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200, .bMaxPacketSize0 = 64,
    .idVendor = 0xCAFE, .idProduct = 0x5C2B, .bcdDevice = 0x0110,
    .iManufacturer = 1, .iProduct = 2, .iSerialNumber = 3, .bNumConfigurations = 1,
};
static const uint8_t cfg_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, TUD_CONFIG_DESC_LEN + TUD_HID_DESC_LEN, 0, 500),
    TUD_HID_DESCRIPTOR(0, 0, HID_ITF_PROTOCOL_NONE, sizeof(mouse_rdesc), EP_IN, 16, 1),
};
static const uint8_t* get_dev(void) { return (const uint8_t*)&dev_desc; }
static const uint8_t* get_cfg(void) { return cfg_desc; }

static int32_t add(int32_t a, int32_t b) { a += b; return a > 32767 ? 32767 : a < -32767 ? -32767 : a; }
void mouse_mode_input(const mouse_input_t* in)
{
    mouse_buttons = in->buttons; mouse_keys = in->keys;
    if (!mouse_open) return;                // don't save up movement for later
    mouse_dx = add(mouse_dx, in->dx); mouse_dy = add(mouse_dy, in->dy);
    mouse_wheel = add(mouse_wheel, in->wheel); mouse_volume = add(mouse_volume, in->volume); mouse_play = add(mouse_play, in->play);
}

static void clear(void)
{ mouse_dx = mouse_dy = mouse_wheel = mouse_volume = mouse_play = 0; sent_buttons = sent_keys = 0; media_down = false; }
static void init(void) { clear(); mouse_buttons = mouse_keys = 0; }

// Writes the next report that is due and returns its length, 0 if there is none.
static uint16_t fill(void)
{
    uint8_t* b = mouse_buf;
    memset(b, 0, sizeof(mouse_buf));
    if (mouse_keys != sent_keys) {
        static const uint8_t code[4] = { HID_KEY_ARROW_LEFT, HID_KEY_ARROW_RIGHT, HID_KEY_ARROW_UP, HID_KEY_ARROW_DOWN };
        b[0] = ID_KEYS;
        for (int i = 0, n = 3; i < 4; i++) if (mouse_keys >> i & 1) b[n++] = code[i];
        sent_keys = mouse_keys;
        return 9;
    }
    if (mouse_dx || mouse_dy || mouse_wheel || mouse_buttons != sent_buttons) {
        const int32_t w = mouse_wheel > 127 ? 127 : mouse_wheel < -127 ? -127 : mouse_wheel;
        b[0] = ID_MOUSE; b[1] = mouse_buttons;
        b[2] = (uint8_t)mouse_dx; b[3] = (uint8_t)((uint32_t)mouse_dx >> 8);
        b[4] = (uint8_t)mouse_dy; b[5] = (uint8_t)((uint32_t)mouse_dy >> 8);
        b[6] = (uint8_t)w;
        mouse_dx = mouse_dy = 0; mouse_wheel -= w; sent_buttons = mouse_buttons;
        return 7;
    }
    if (media_down || mouse_play || mouse_volume) {     // each step is a press, then a release
        b[0] = ID_MEDIA;
        if (media_down) {}
        else if (mouse_play) { b[1] = HID_USAGE_CONSUMER_PLAY_PAUSE; mouse_play--; }
        else { b[1] = mouse_volume > 0 ? HID_USAGE_CONSUMER_VOLUME_INCREMENT : HID_USAGE_CONSUMER_VOLUME_DECREMENT; mouse_volume += mouse_volume > 0 ? -1 : 1; }
        media_down = !media_down;
        return 3;
    }
    return 0;
}

static void task(void)
{
    if (!mouse_open) return;
    if (!tud_ready()) { clear(); return; }  // asleep
    if (usbd_edpt_busy(0, EP_IN)) return;
    const uint16_t n = fill();
    if (n) usbd_edpt_xfer(0, EP_IN, mouse_buf, n);
}

// ---- class driver ----
static void drv_init(void) {}
static bool drv_deinit(void) { return true; }
static void drv_reset(uint8_t rhport) { (void)rhport; mouse_open = false; clear(); }
static uint16_t drv_open(uint8_t rhport, tusb_desc_interface_t const* d, uint16_t max)
{
    if (d->bInterfaceClass != TUSB_CLASS_HID || max < 25) return 0;
    TU_ASSERT(usbd_edpt_open(rhport, (tusb_desc_endpoint_t const*)((const uint8_t*)d + 18)), 0);
    mouse_open = true;
    return 25;
}
static bool drv_ctl(uint8_t rhport, uint8_t stage, tusb_control_request_t const* r)
{
    if (stage != CONTROL_STAGE_SETUP) return true;
    if (r->bmRequestType_bit.type == TUSB_REQ_TYPE_STANDARD) {
        if (r->bRequest != TUSB_REQ_GET_DESCRIPTOR) return false;
        if (r->wValue >> 8 == HID_DESC_TYPE_REPORT) return tud_control_xfer(rhport, r, (void*)(uintptr_t)mouse_rdesc, sizeof(mouse_rdesc));
        if (r->wValue >> 8 == HID_DESC_TYPE_HID) return tud_control_xfer(rhport, r, (void*)(uintptr_t)&cfg_desc[18], 9);
        return false;
    }
    if (r->bmRequestType_bit.type != TUSB_REQ_TYPE_CLASS) return false;
    static uint8_t idle, state[9];
    switch (r->bRequest) {
    case HID_REQ_CONTROL_SET_IDLE:   idle = r->wValue >> 8; return tud_control_status(rhport, r);
    case HID_REQ_CONTROL_SET_REPORT: return r->wLength <= sizeof(state) && tud_control_xfer(rhport, r, state, r->wLength);   // keyboard lights, unused
    case HID_REQ_CONTROL_GET_IDLE:   return tud_control_xfer(rhport, r, &idle, 1);
    case HID_REQ_CONTROL_GET_REPORT: {
        const uint8_t id = (uint8_t)r->wValue;
        if (r->wValue >> 8 != HID_REPORT_TYPE_INPUT || id < ID_MOUSE || id > ID_MEDIA) return false;
        memset(state, 0, sizeof(state)); state[0] = id;
        return tud_control_xfer(rhport, r, state, id == ID_MOUSE ? 7 : id == ID_KEYS ? 9 : 3);
    }
    }
    return false;
}
static bool drv_xfer(uint8_t rhport, uint8_t ep, xfer_result_t res, uint32_t n)
{ (void)rhport; (void)ep; (void)res; (void)n; return true; }

static const usbd_class_driver_t driver = {
    .name = "MOUSE", .init = drv_init, .deinit = drv_deinit, .reset = drv_reset, .open = drv_open,
    .control_xfer_cb = drv_ctl, .xfer_cb = drv_xfer,
};
static const usbd_class_driver_t* get_driver(void) { return &driver; }

const usbd_mode_t mouse_mode = {
    .name = "Mouse", .mode = USB_OUTPUT_MODE_MOUSE,
    .get_device_descriptor = get_dev, .get_config_descriptor = get_cfg,
    .init = init, .get_class_driver = get_driver, .task = task,
};
