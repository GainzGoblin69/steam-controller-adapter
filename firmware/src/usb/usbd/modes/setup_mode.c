// setup_mode.c - WebUSB settings interface for the companion web app
// SPDX-License-Identifier: Apache-2.0
//
// One vendor interface with no endpoints: everything runs over EP0 vendor
// requests, so it costs almost no memory and works on Android and desktop.
#include "../usbd_mode.h"
#include "device/usbd_pvt.h"
#include "platform/platform.h"
#include "core/services/players/feedback.h"
#include "core/services/players/manager.h"
#include "apps/usb2usb/sc2_cfg.h"
#include "usb/usbh/hid/devices/vendors/valve/sc2_map.h"
#include "pico/bootrom.h"
#include <string.h>

#define PROTO_VERSION 1
enum { REQ_INFO = 1, REQ_GET = 2, REQ_SET = 3, REQ_SAVE = 4, REQ_STATUS = 5, REQ_LIVE = 6,
       REQ_LEAVE = 7, REQ_RUMBLE = 8, REQ_DEFAULTS = 9, REQ_URL = 0x20, REQ_MS = 0x21 };
enum { ST_IDLE, ST_BUSY, ST_OK, ST_FAILED };
#define LEAVE_BOOTLOADER 0xB007

typedef struct __attribute__((packed)) {
    char     magic[4];          // "SC2A"
    uint8_t  proto, cfg_version;
    uint16_t cfg_size, live_size;
    uint32_t modes;             // bit n = play mode n can be entered (REQ_LEAVE value)
    uint16_t last_mode;
    char     fw[16];
    uint8_t  id[8];
} info_t;

static const tusb_desc_device_t dev_desc = {
    .bLength = sizeof(tusb_desc_device_t), .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0210, .bMaxPacketSize0 = 64,
    .idVendor = 0xCafe, .idProduct = 0x5C2A, .bcdDevice = 0x0100,
    .iManufacturer = 1, .iProduct = 2, .iSerialNumber = 3, .bNumConfigurations = 1,
};
static const uint8_t cfg_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, TUD_CONFIG_DESC_LEN + 9, 0, 500),
    9, TUSB_DESC_INTERFACE, 0, 0, 0, TUSB_CLASS_VENDOR_SPECIFIC, 0, 0, 0,
};

#define MS_LEN 0xA2
static const uint8_t bos[] = {
    TUD_BOS_DESCRIPTOR(TUD_BOS_DESC_LEN + TUD_BOS_WEBUSB_DESC_LEN + TUD_BOS_MICROSOFT_OS_DESC_LEN, 2),
    TUD_BOS_WEBUSB_DESCRIPTOR(REQ_URL, 1),
    TUD_BOS_MS_OS_20_DESCRIPTOR(MS_LEN, REQ_MS),
};
#define W(c) (c), 0
static const uint8_t ms_os[] = {      // Windows: bind WinUSB automatically
    U16_TO_U8S_LE(10), U16_TO_U8S_LE(MS_OS_20_SET_HEADER_DESCRIPTOR), U32_TO_U8S_LE(0x06030000), U16_TO_U8S_LE(MS_LEN),
    U16_TO_U8S_LE(20), U16_TO_U8S_LE(MS_OS_20_FEATURE_COMPATBLE_ID),
    'W','I','N','U','S','B',0,0, 0,0,0,0,0,0,0,0,
    U16_TO_U8S_LE(132), U16_TO_U8S_LE(MS_OS_20_FEATURE_REG_PROPERTY), U16_TO_U8S_LE(7), U16_TO_U8S_LE(42),
    W('D'),W('e'),W('v'),W('i'),W('c'),W('e'),W('I'),W('n'),W('t'),W('e'),W('r'),W('f'),W('a'),W('c'),W('e'),
    W('G'),W('U'),W('I'),W('D'),W('s'),W(0), U16_TO_U8S_LE(80),
    W('{'),W('5'),W('C'),W('2'),W('A'),W('9'),W('E'),W('1'),W('0'),W('-'),W('7'),W('B'),W('3'),W('4'),W('-'),
    W('4'),W('D'),W('0'),W('F'),W('-'),W('9'),W('A'),W('6'),W('2'),W('-'),W('3'),W('F'),W('8'),W('C'),W('1'),
    W('D'),W('5'),W('E'),W('7'),W('0'),W('B'),W('4'),W('}'),W(0),W(0),
};
_Static_assert(sizeof(ms_os) == MS_LEN, "MS OS descriptor");
#define URL "gainzgoblin69.github.io/steam-controller-adapter/"
static const struct __attribute__((packed)) { uint8_t len, type, scheme; char url[sizeof(URL) - 1]; }
    url_desc = { 3 + sizeof(URL) - 1, 3, 1, URL };

const uint8_t* setup_mode_bos(void) { return bos; }

static uint8_t   xfer[sizeof(sc2_cfg_t)] __attribute__((aligned(4)));
static uint8_t   status;
static int32_t   leave = -1;
static uint32_t  leave_at, rumble_until;
static bool      want_save;

static bool playable(uint16_t m)
{ return m == USB_OUTPUT_MODE_XINPUT || m == USB_OUTPUT_MODE_SWITCH_PRO ||
         m == USB_OUTPUT_MODE_SWITCH || m == USB_OUTPUT_MODE_DUALSENSE ||
         m == USB_OUTPUT_MODE_STEAM ||
         m == USB_OUTPUT_MODE_MOUSE; }

static bool reply(uint8_t rhport, tusb_control_request_t const* r, const void* d, uint16_t n)
{ return tud_control_xfer(rhport, r, (void*)(uintptr_t)d, n); }

bool setup_mode_control(uint8_t rhport, uint8_t stage, tusb_control_request_t const* r)
{
    const bool in = r->bmRequestType_bit.direction == TUSB_DIR_IN;
    if (stage == CONTROL_STAGE_DATA && r->bRequest == REQ_SET) {
        sc2_cfg_t c;
        memcpy(&c, xfer, sizeof(c));
        if (!sc2_cfg_valid(&c)) { status = ST_FAILED; return false; }   // stall
        sc2_cfg = c; status = ST_OK;
        return true;
    }
    if (stage != CONTROL_STAGE_SETUP) return true;
    switch (r->bRequest) {
    case REQ_INFO: if (in) {
        static info_t i;
        i = (info_t){ .magic = {'S','C','2','A'}, .proto = PROTO_VERSION, .cfg_version = SC2_CFG_VERSION,
            .cfg_size = sizeof(sc2_cfg_t), .live_size = sizeof(sc2_live_t),
            .modes = 1u << USB_OUTPUT_MODE_XINPUT | 1u << USB_OUTPUT_MODE_SWITCH_PRO | 1u << USB_OUTPUT_MODE_SWITCH |
                     1u << USB_OUTPUT_MODE_DUALSENSE | 1u << USB_OUTPUT_MODE_STEAM |
                     1u << USB_OUTPUT_MODE_MOUSE |
                     1u << 31 |  // not a mode: has the turn-off timer
                     1u << 30 |  // nor this: mouse mode has the right stick setting
                     1u << 29,   // trackpad haptics
            .fw = SC2_FW_VERSION };
        platform_get_unique_id(i.id, sizeof(i.id));
        return reply(rhport, r, &i, sizeof(i)); } break;
    case REQ_GET:  if (in) { memcpy(xfer, &sc2_cfg, sizeof(xfer)); return reply(rhport, r, xfer, sizeof(xfer)); } break;
    case REQ_SET:  if (!in && r->wLength == sizeof(sc2_cfg_t)) return tud_control_xfer(rhport, r, xfer, sizeof(xfer)); break;
    case REQ_SAVE: if (!in) { want_save = true; status = ST_BUSY; return tud_control_status(rhport, r); } break;
    case REQ_STATUS: if (in) return reply(rhport, r, &status, 1); break;
    case REQ_LIVE: if (in) { static sc2_live_t l; l = sc2_live; return reply(rhport, r, &l, sizeof(l)); } break;
    case REQ_LEAVE: if (!in && (playable(r->wValue) || r->wValue == LEAVE_BOOTLOADER)) {
        leave = r->wValue; leave_at = platform_time_ms(); return tud_control_status(rhport, r); } break;
    case REQ_RUMBLE: if (!in) {
        uint8_t v = (uint8_t)r->wValue;
        for (int i = 0; i < playersCount; i++) feedback_set_rumble((uint8_t)i, v, v);
        rumble_until = platform_time_ms() + 400;
        return tud_control_status(rhport, r); } break;
    case REQ_DEFAULTS: if (!in) { sc2_cfg_defaults(&sc2_cfg); return tud_control_status(rhport, r); } break;
    case REQ_URL: if (in && r->wIndex == 2) return reply(rhport, r, &url_desc, sizeof(url_desc)); break;
    case REQ_MS:  if (in && r->wIndex == 7) return reply(rhport, r, ms_os, sizeof(ms_os)); break;
    }
    return false;
}

static void init(void) { status = ST_IDLE; leave = -1; }
static bool send_report(uint8_t p, const input_event_t* e, const profile_output_t* o, uint32_t b)
{ (void)p; (void)e; (void)o; (void)b; return true; }

static void task(void)
{
    uint32_t now = platform_time_ms();
    if (want_save) { want_save = false; status = sc2_cfg_save() ? ST_OK : ST_FAILED; }
    if (rumble_until && (int32_t)(now - rumble_until) >= 0) {
        rumble_until = 0;
        for (int i = 0; i < playersCount; i++) feedback_set_rumble((uint8_t)i, 0, 0);
    }
    if (leave >= 0 && now - leave_at > 100) {       // let the reply go out first
        int32_t m = leave; leave = -1;
        if (m == LEAVE_BOOTLOADER) {
            tud_disconnect();
            platform_sleep_ms(300);
            reset_usb_boot(0, 1);                   // no USB drive, update interface only
        }
        usbd_set_mode((usb_output_mode_t)m);
    }
}

// Minimal class driver: claims the interface so SET_CONFIGURATION succeeds.
static void drv_init(void) {}
static bool drv_deinit(void) { return true; }
static void drv_reset(uint8_t rhport) { (void)rhport; }
static uint16_t drv_open(uint8_t rhport, tusb_desc_interface_t const* d, uint16_t max)
{ (void)rhport; return (d->bInterfaceClass == TUSB_CLASS_VENDOR_SPECIFIC && max >= 9) ? 9 : 0; }
static bool drv_ctl(uint8_t rhport, uint8_t s, tusb_control_request_t const* r)
{ (void)rhport; (void)s; (void)r; return false; }
static bool drv_xfer(uint8_t rhport, uint8_t ep, xfer_result_t res, uint32_t n)
{ (void)rhport; (void)ep; (void)res; (void)n; return true; }
static const usbd_class_driver_t driver = {
    .name = "SETUP", .init = drv_init, .deinit = drv_deinit, .reset = drv_reset, .open = drv_open,
    .control_xfer_cb = drv_ctl, .xfer_cb = drv_xfer,
};
static const usbd_class_driver_t* get_driver(void) { return &driver; }
static const uint8_t* get_dev(void) { return (const uint8_t*)&dev_desc; }
static const uint8_t* get_cfg(void) { return cfg_desc; }

const usbd_mode_t setup_mode = {
    .name = "Setup", .mode = USB_OUTPUT_MODE_SETUP,
    .get_device_descriptor = get_dev, .get_config_descriptor = get_cfg,
    .init = init, .send_report = send_report, .get_class_driver = get_driver, .task = task,
};
