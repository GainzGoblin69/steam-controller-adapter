// switch_pro_mode.c - wired Nintendo Switch Pro Controller output mode
// SPDX-License-Identifier: MIT
// Descriptors follow GP2040-CE / Pico-DualSense-Switch-Bridge (both MIT).
#include "../usbd_mode.h"
#include "switch_pro_proto.h"
#include "core/buttons.h"
#include "platform/platform.h"
#include <string.h>


static const tusb_desc_device_t dev_desc = {
    .bLength = sizeof(tusb_desc_device_t), .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200, .bMaxPacketSize0 = 64,
    .idVendor = 0x057E, .idProduct = 0x2009, .bcdDevice = 0x0210,
    .iManufacturer = 1, .iProduct = 2, .iSerialNumber = 3, .bNumConfigurations = 1,
};

static const uint8_t report_desc[] = {
    0x05, 0x01, 0x15, 0x00, 0x09, 0x04, 0xa1, 0x01,
    0x85, 0x30, 0x05, 0x01, 0x05, 0x09, 0x19, 0x01,
    0x29, 0x0a, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01,
    0x95, 0x0a, 0x55, 0x00, 0x65, 0x00, 0x81, 0x02,
    0x05, 0x09, 0x19, 0x0b, 0x29, 0x0e, 0x15, 0x00,
    0x25, 0x01, 0x75, 0x01, 0x95, 0x04, 0x81, 0x02,
    0x75, 0x01, 0x95, 0x02, 0x81, 0x03,
    0x0b, 0x01, 0x00, 0x01, 0x00, 0xa1, 0x00,
    0x0b, 0x30, 0x00, 0x01, 0x00,
    0x0b, 0x31, 0x00, 0x01, 0x00,
    0x0b, 0x32, 0x00, 0x01, 0x00,
    0x0b, 0x35, 0x00, 0x01, 0x00,
    0x15, 0x00, 0x27, 0xff, 0xff, 0x00, 0x00,
    0x75, 0x10, 0x95, 0x04, 0x81, 0x02, 0xc0,
    0x0b, 0x39, 0x00, 0x01, 0x00,
    0x15, 0x00, 0x25, 0x07, 0x35, 0x00, 0x46, 0x3b,
    0x01, 0x65, 0x14, 0x75, 0x04, 0x95, 0x01, 0x81,
    0x02, 0x05, 0x09, 0x19, 0x0f, 0x29, 0x12, 0x15,
    0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x04, 0x81,
    0x02, 0x75, 0x08, 0x95, 0x34, 0x81, 0x03,
    0x06, 0x00, 0xff,
    0x85, 0x21, 0x09, 0x01, 0x75, 0x08, 0x95, 0x3f,
    0x81, 0x03,
    0x85, 0x81, 0x09, 0x02, 0x75, 0x08, 0x95, 0x3f,
    0x81, 0x03,
    0x85, 0x01, 0x09, 0x03, 0x75, 0x08, 0x95, 0x3f,
    0x91, 0x83,
    0x85, 0x10, 0x09, 0x04, 0x75, 0x08, 0x95, 0x3f,
    0x91, 0x83,
    0x85, 0x80, 0x09, 0x05, 0x75, 0x08, 0x95, 0x3f,
    0x91, 0x83,
    0x85, 0x82, 0x09, 0x06, 0x75, 0x08, 0x95, 0x3f,
    0x91, 0x83, 0xc0,
};
_Static_assert(sizeof(report_desc) == 203, "Pro Controller report descriptor");

static const uint8_t cfg_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, TUD_CONFIG_DESC_LEN + TUD_HID_INOUT_DESC_LEN,
                          TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 500),
    9, TUSB_DESC_INTERFACE, 0, 0, 2, TUSB_CLASS_HID, 0, 0, 0,
    9, HID_DESC_TYPE_HID, U16_TO_U8S_LE(0x0111), 0, 1, HID_DESC_TYPE_REPORT,
    U16_TO_U8S_LE(sizeof(report_desc)),
    7, TUSB_DESC_ENDPOINT, 0x81, TUSB_XFER_INTERRUPT, U16_TO_U8S_LE(64), 8,
    7, TUSB_DESC_ENDPOINT, 0x01, TUSB_XFER_INTERRUPT, U16_TO_U8S_LE(64), 8,
};

static void restart(void)
{
    uint8_t id[8] = {0}, mac[6] = {0x02};   // locally administered address
    platform_get_unique_id(id, sizeof(id));
    memcpy(&mac[1], &id[3], 5);
    swpro_init(mac);
}

static bool send_report(uint8_t player, const input_event_t* ev,
                        const profile_output_t* po, uint32_t buttons)
{
    (void)player;
    swpro_state_t s = {
        .buttons = buttons,
        .lx = po->left_x, .ly = po->left_y, .rx = po->right_x, .ry = po->right_y,
        .zl = (buttons & JP_BUTTON_L2) != 0,
        .zr = (buttons & JP_BUTTON_R2) != 0,
        .battery = ev->battery_level, .charging = ev->battery_charging,
    };
    swpro_set_state(&s);
    if (po->has_motion)
        swpro_add_motion(po->accel, po->gyro, ev->accel_range, ev->gyro_range);
    return true;
}

static void task(void)
{
    static bool was_mounted;
    bool m = tud_mounted();
    if (was_mounted && !m) restart();      // console re-plug: fresh handshake
    was_mounted = m;
    if (!tud_hid_ready()) return;
    uint8_t r[SWPRO_REPORT_SIZE];
    if (swpro_next_report(platform_time_ms(), r)) tud_hid_report(0, r, sizeof(r));
}

static void handle_output(uint8_t report_id, const uint8_t* data, uint16_t len)
{
    uint8_t b[SWPRO_REPORT_SIZE];
    uint16_t o = 0;
    if (report_id) b[o++] = report_id;     // control SET_REPORT strips the ID
    if (len > sizeof(b) - o) len = sizeof(b) - o;
    memcpy(&b[o], data, len);
    swpro_handle_output(b, (uint16_t)(len + o), platform_time_ms());
}

static bool get_feedback(output_feedback_t* fb)
{
    static uint8_t pl, pr;
    uint8_t l, r;
    swpro_get_rumble(platform_time_ms(), &l, &r);
    if (l == pl && r == pr) return false;
    pl = l; pr = r;
    fb->rumble_left = l; fb->rumble_right = r;
    fb->dirty = true;
    return true;
}

static const uint8_t* get_dev(void) { return (const uint8_t*)&dev_desc; }
static const uint8_t* get_cfg(void) { return cfg_desc; }
static const uint8_t* get_rpt(void) { return report_desc; }

const usbd_mode_t switch_pro_mode = {
    .name = "Switch Pro", .mode = USB_OUTPUT_MODE_SWITCH_PRO,
    .get_device_descriptor = get_dev, .get_config_descriptor = get_cfg,
    .get_report_descriptor = get_rpt,
    .init = restart, .send_report = send_report,
    .handle_output = handle_output, .get_feedback = get_feedback, .task = task,
};
