// PS5 mode: decode reports and calibration the way PC games' libraries do.
#include <stdio.h>
#include <math.h>
#include <string.h>
#include "usb/usbd/modes/dualsense_mode.c"
#include "usb/usbd/modes/ps5_pc_mode.c"
static uint32_t T = 1; static uint8_t rep[64]; static int fails, ready = 1;
uint32_t platform_time_ms(void) { return T; }
void platform_get_unique_id(uint8_t* b, size_t n) { for (size_t i = 0; i < n; i++) b[i] = (uint8_t)(i + 1); }
bool tud_hid_n_ready(uint8_t i) { return ready; }
bool tud_hid_n_report(uint8_t i, uint8_t id, void const* d, uint16_t n) { rep[0] = id; memcpy(rep + 1, d, n); return n == 63; }
bool usbd_edpt_iso_alloc(uint8_t r, uint8_t e, uint16_t n) { return true; }
bool usbd_edpt_iso_activate(uint8_t r, tusb_desc_endpoint_t const* d) { return d->bLength == 9 && d->bDescriptorType == 5; }
bool usbd_edpt_xfer(uint8_t r, uint8_t e, uint8_t* b, uint16_t n) { return true; }
bool tud_control_xfer(uint8_t r, tusb_control_request_t const* q, void* b, uint16_t n) { return true; }
bool tud_control_status(uint8_t r, tusb_control_request_t const* q) { return true; }
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)
#define NEAR(a, b, t) CHECK(fabs((a) - (b)) <= (t), #a " = %f want %f", (double)(a), (double)(b))
static int s16(const uint8_t* p) { return (int16_t)(p[0] | p[1] << 8); }
static void sound(int l, int r, int ms) { int16_t s[48 * 4] = {0}; static int n;
    for (; ms--; T++) { for (int i = 0; i < 48; i++, n++) { double w = sin(n * 2 * M_PI * 160 / 48000); s[i*4+2] = l * w; s[i*4+3] = r * w; s[i*4] = 30000; } ps5_pc_haptics(s, 48, T); } }

int main(void)
{
    const usbd_mode_t* m = &ps5_pc_mode; output_feedback_t f; m->init();
    // descriptor walk
    const uint8_t* d = m->get_config_descriptor(); int n = 0, itf = 0, eps = 0; CHECK((d[2] | d[3] << 8) == 227, "length");
    while (n < 227) { if (d[n+1] == 4 && !d[n+3]) itf++; if (d[n+1] == 5) eps++; n += d[n]; } CHECK(n == 227 && itf == 4 && eps == 4, "%d %d %d", n, itf, eps);
    for (int i = 0, off = 9; i < 3; i++) { off += drv_open(0, (void*)(d + off), 227 - off); CHECK(d[off+1] == 4 && d[off+2] == i + 1, "claims interface %d", i); }
    // motion through the calibration, as SDL does it
    uint8_t c[64] = {5}; CHECK(m->get_report(5, HID_REPORT_TYPE_FEATURE, c + 1, 63) == 40, "calibration size");
    double num = (s16(c+19) + s16(c+21)) * 1024.0, gs = num / (s16(c+7) - s16(c+9)) / 1024.0, as = 2.0 / (s16(c+23) - s16(c+25));
    input_event_t e = { .has_motion = true, .gyro_range = 2000, .accel_range = 2000, .gyro = { 1638, -3277, 16384 }, .accel = { 0, 16384, -8192 },
                        .has_touch = true, .battery_level = 70 };
    e.touch[0].active = true; e.touch[0].x = 65535; e.touch[0].y = 32768;
    profile_output_t o = { .left_x = 10, .left_y = 20, .right_x = 30, .right_y = 40, .l2_analog = 200, .r2_analog = 0 };
    CHECK(m->send_report(0, &e, &o, JP_BUTTON_B1 | JP_BUTTON_A2 | JP_BUTTON_DU | JP_BUTTON_L3), "sent");
    CHECK(rep[0] == 1 && rep[1] == 10 && rep[4] == 40 && rep[5] == 200 && rep[8] == 0x20 && rep[9] == 0x44 && (rep[10] & 7) == 2, "buttons %x %x %x", rep[8], rep[9], rep[10]);
    NEAR(s16(rep+16) * gs, 100, .5); NEAR(s16(rep+18) * gs, -200, .5); NEAR(s16(rep+20) * gs, 1000, .5); NEAR(s16(rep+24) * as, 1, .001); NEAR(s16(rep+26) * as, -.5, .001);
    CHECK(!(rep[33] & 0x80) && (rep[37] & 0x80), "one finger"); NEAR(rep[34] | (rep[35] & 15) << 8, 1919, 1); NEAR(rep[35] >> 4 | rep[36] << 4, 539, 1);
    CHECK((rep[53] & 15) == 7, "battery %x", rep[53]); CHECK((rep[28] | rep[29] << 8 | rep[30] << 16) == 3000, "timestamp");
    CHECK(m->get_report(9, HID_REPORT_TYPE_FEATURE, c, 63) == 19, "address"); CHECK(m->get_report(0x20, HID_REPORT_TYPE_FEATURE, c, 63) == 63, "firmware");
    // rumble the simple way
    uint8_t out[48] = { 2, 3, 0, 90, 200 }; m->handle_output(0, out, 48);
    memset(&f, 0, sizeof f); CHECK(m->get_feedback(&f) && f.rumble_left == 200 && f.rumble_right == 90, "rumble %d %d", f.rumble_left, f.rumble_right);
    memset(&f, 0, sizeof f); CHECK(!m->get_feedback(&f), "no repeats");
    out[3] = out[4] = 0; m->handle_output(0, out, 48); CHECK(m->get_feedback(&f) && !f.rumble_left && !f.rumble_right, "stops");
    // vibration sent as sound: right side only, then silence, then the stream just ends
    T = 1000; sound(0, 20000, 50); CHECK(m->get_feedback(&f) && !f.rumble_left && f.rumble_right > 200, "sound %d %d", f.rumble_left, f.rumble_right);
    sound(0, 0, 100); CHECK(m->get_feedback(&f) && !f.rumble_right, "silence %d", f.rumble_right);
    sound(8000, 0, 30); CHECK(m->get_feedback(&f) && f.rumble_left > 60 && f.rumble_left < 130, "medium %d", f.rumble_left);
    T += 100; CHECK(m->get_feedback(&f) && !f.rumble_left, "stream ended"); CHECK(!m->get_feedback(&f), "quiet");
    // steady tone must not flood the controller's radio
    T += 100; int k = 0; for (int i = 0; i < 1000; i++) { sound(12000, 12000, 1); k += m->get_feedback(&f); } CHECK(k < 90, "%d updates a second", k);
    printf(fails ? "%d FAILED\n" : "PS5: all passed (%d updates/s)\n", fails ? fails : k); return fails != 0;
}
