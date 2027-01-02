// mouse_mode.c - the controller as a plain USB mouse (see sc2_map.c for the pads)
// SPDX-License-Identifier: Apache-2.0
#include "../usbd_mode.h"
#include "device/usbd_pvt.h"
#include "mouse_mode.h"
#include "tusb.h"
#include <string.h>

#define EP_IN 0x81

static int32_t mouse_dx, mouse_dy, mouse_wheel;
static uint8_t mouse_buttons, sent_buttons;
static bool    mouse_open;
static uint8_t mouse_buf[8] __attribute__((aligned(4)));

static const uint8_t mouse_rdesc[] = {
    0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x09, 0x01, 0xA1, 0x00,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x03, 0x15, 0x00, 0x25, 0x01, 0x95, 0x03, 0x75, 0x01, 0x81, 0x02,  // 3 buttons
    0x95, 0x01, 0x75, 0x05, 0x81, 0x01,
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x16, 0x01, 0x80, 0x26, 0xFF, 0x7F, 0x75, 0x10, 0x95, 0x02, 0x81, 0x06,  // X, Y
    0x09, 0x38, 0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x01, 0x81, 0x06,                          // wheel
    0xC0, 0xC0,
};
static const tusb_desc_device_t dev_desc = {
    .bLength = sizeof(tusb_desc_device_t), .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200, .bMaxPacketSize0 = 64,
    .idVendor = 0xCAFE, .idProduct = 0x5C2B, .bcdDevice = 0x0100,
    .iManufacturer = 1, .iProduct = 2, .iSerialNumber = 3, .bNumConfigurations = 1,
};
static const uint8_t cfg_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, TUD_CONFIG_DESC_LEN + TUD_HID_DESC_LEN, 0, 500),
    TUD_HID_DESCRIPTOR(0, 0, HID_ITF_PROTOCOL_NONE, sizeof(mouse_rdesc), EP_IN, 8, 1),
};
static const uint8_t* get_dev(void) { return (const uint8_t*)&dev_desc; }
static const uint8_t* get_cfg(void) { return cfg_desc; }

static int32_t add(int32_t a, int32_t b) { a += b; return a > 32767 ? 32767 : a < -32767 ? -32767 : a; }
void mouse_mode_input(int32_t dx, int32_t dy, int32_t wheel, uint8_t buttons)
{
    mouse_buttons = buttons;
    if (!mouse_open) return;                // don't save up movement for later
    mouse_dx = add(mouse_dx, dx); mouse_dy = add(mouse_dy, dy); mouse_wheel = add(mouse_wheel, wheel);
}

static void clear(void) { mouse_dx = mouse_dy = mouse_wheel = 0; sent_buttons = 0; }
static void init(void) { clear(); mouse_buttons = 0; }

static void fill(void)
{
    const int32_t w = mouse_wheel > 127 ? 127 : mouse_wheel < -127 ? -127 : mouse_wheel;
    mouse_buf[0] = mouse_buttons;
    mouse_buf[1] = (uint8_t)mouse_dx; mouse_buf[2] = (uint8_t)((uint32_t)mouse_dx >> 8);
    mouse_buf[3] = (uint8_t)mouse_dy; mouse_buf[4] = (uint8_t)((uint32_t)mouse_dy >> 8);
    mouse_buf[5] = (uint8_t)w;
    mouse_dx = mouse_dy = 0; mouse_wheel -= w; sent_buttons = mouse_buttons;
}

static void task(void)
{
    if (!mouse_open) return;
    if (!tud_ready()) { clear(); return; }  // asleep
    if (!mouse_dx && !mouse_dy && !mouse_wheel && mouse_buttons == sent_buttons) return;
    if (usbd_edpt_busy(0, EP_IN)) return;
    fill();
    usbd_edpt_xfer(0, EP_IN, mouse_buf, 6);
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
    static uint8_t idle, state[6];
    switch (r->bRequest) {
    case HID_REQ_CONTROL_SET_IDLE:   idle = r->wValue >> 8; return tud_control_status(rhport, r);
    case HID_REQ_CONTROL_GET_IDLE:   return tud_control_xfer(rhport, r, &idle, 1);
    case HID_REQ_CONTROL_GET_REPORT: state[0] = mouse_buttons; return tud_control_xfer(rhport, r, state, sizeof(state));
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
