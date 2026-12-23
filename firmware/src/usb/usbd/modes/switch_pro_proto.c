// switch_pro_proto.c - see switch_pro_proto.h
// SPDX-License-Identifier: MIT
#include "switch_pro_proto.h"
#include "core/buttons.h"
#include <string.h>

// Calibration we present: stick full travel is centre 0x800 +/- 0x6A4.
#define STICK_CENTER 0x800
#define STICK_TRAVEL 0x6A4
#define REPLY_QUEUE  4
#define RUMBLE_STALE_MS 200   // console refreshes active rumble far more often

static const uint8_t factory_spi[] = {           // 0x6000..
    0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
    0xff,0xff,0x03,0xa0,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0x02,0xff,0xff,0xff,0xff,
    // 0x6020 motion: accel origin, accel coeff 0x4000, gyro origin, gyro coeff 0x343B
    0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x40,0x00,0x40,0x00,0x40,
    0x00,0x00,0x00,0x00,0x00,0x00, 0x3b,0x34,0x3b,0x34,0x3b,0x34,
    0xff,0xff,0xff,0xff,0xff,
    // 0x603D left stick: max, centre, min     0x6046 right stick: centre, min, max
    0xa4,0x46,0x6a,0x00,0x08,0x80,0xa4,0x46,0x6a,
    0x00,0x08,0x80,0xa4,0x46,0x6a,0xa4,0x46,0x6a,
    0xff,
    // 0x6050 body, buttons, left grip, right grip
    0x1b,0x1b,0x1d, 0xff,0xff,0xff, 0x46,0x46,0x46, 0x46,0x46,0x46, 0x01,
    0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
    0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
    0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
    // 0x6080 motion horizontal offsets, then stick parameters (x2)
    0x50,0xfd,0x00,0x00,0xc6,0x0f,
    0x0f,0x30,0x61,0xae,0x90,0xd9,0xd4,0x14,0x54,0x41,0x15,0x54,0xc7,0x79,0x9c,0x33,0x36,0x63,
    0x0f,0x30,0x61,0xae,0x90,0xd9,0xd4,0x14,0x54,0x41,0x15,0x54,0xc7,0x79,0x9c,0x33,0x36,0x63,
};
_Static_assert(sizeof(factory_spi) == 0xAA, "factory SPI layout");

static struct {
    uint8_t  mac[6];
    swpro_state_t st;
    uint8_t  counter;
    bool     identified, streaming, imu_on, vib_on;
    uint8_t  leds;
    uint8_t  q[REPLY_QUEUE][SWPRO_REPORT_SIZE];
    uint8_t  qh, qn;
    int32_t  acc_sum[3], gyr_sum[3];
    uint16_t motion_n;
    int16_t  acc[3], gyr[3];          // last values, already in Switch frame/scale
    uint32_t last_motion_ms;
    bool     have_motion, motion_new;
    uint8_t  rl, rr;
    uint32_t rumble_ms;
    uint8_t  user_cal[0x100];         // console motion/stick calibration (RAM only)
} P;

void swpro_init(const uint8_t mac[6])
{
    memset(&P, 0, sizeof(P));
    memcpy(P.mac, mac, 6);
    memset(P.user_cal, 0xff, sizeof(P.user_cal));
    P.st.lx = P.st.ly = P.st.rx = P.st.ry = 128;
}

void swpro_set_state(const swpro_state_t* s) { P.st = *s; }
uint8_t swpro_player_leds(void) { return P.leds; }

static int16_t clamp16(int32_t v)
{ return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v; }

void swpro_add_motion(const int16_t a[3], const int16_t g[3],
                      uint16_t accel_mg, uint16_t gyro_dps)
{
    if (!accel_mg) accel_mg = 4000;
    if (!gyro_dps) gyro_dps = 2000;
    // Switch: 4096 counts/g; 14.2842 counts/dps. Input: 32768 counts = range.
    // Frame (inverse of SDL's Switch driver): X = -z, Y = -x, Z = +y.
    const int32_t as[3] = { -(int32_t)a[2], -(int32_t)a[0], a[1] };
    const int32_t gs[3] = { -(int32_t)g[2], -(int32_t)g[0], g[1] };
    for (int i = 0; i < 3; i++) {
        P.acc_sum[i] += clamp16((int32_t)(((int64_t)as[i] * accel_mg) / 8000));
        P.gyr_sum[i] += clamp16((int32_t)(((int64_t)gs[i] * gyro_dps * 143) / 327680));
    }
    P.motion_n++;
    P.motion_new = true;
}

static void latch_motion(uint32_t now)
{
    if (P.motion_new) {
        for (int i = 0; i < 3; i++) {
            P.acc[i] = (int16_t)(P.acc_sum[i] / P.motion_n);
            P.gyr[i] = (int16_t)(P.gyr_sum[i] / P.motion_n);
            P.acc_sum[i] = P.gyr_sum[i] = 0;
        }
        P.motion_n = 0;
        P.motion_new = false;
        P.have_motion = true;
        P.last_motion_ms = now;
    } else if (P.have_motion && now - P.last_motion_ms > 100) {
        memset(P.gyr, 0, sizeof(P.gyr));   // stream stopped: don't keep spinning
    }
}

static uint16_t stick12(uint8_t v)
{
    int32_t d = (int32_t)v - 128;
    if (d < -127) d = -127;
    return (uint16_t)(STICK_CENTER + d * STICK_TRAVEL / 127);
}

static void pack_stick(uint8_t* o, uint8_t x8, uint8_t y8)
{
    uint16_t x = stick12(x8), y = (uint16_t)(2 * STICK_CENTER - stick12(y8));
    o[0] = (uint8_t)x;
    o[1] = (uint8_t)((x >> 8) | ((y & 0x0f) << 4));
    o[2] = (uint8_t)(y >> 4);
}

static void fill_input(uint8_t* o)               // 10 bytes at report[2]
{
    uint32_t b = P.st.buttons;
    uint8_t lvl = P.st.battery;
    uint8_t bat = !lvl ? 8 : lvl > 75 ? 8 : lvl > 45 ? 6 : lvl > 20 ? 4 : 2;
    o[0] = (uint8_t)((bat | (P.st.charging ? 1 : 0)) << 4);
    uint8_t r = 0, m = 0x80, l = 0;              // 0x80: wired
    if (b & JP_BUTTON_B3) r |= 0x01;             // Y
    if (b & JP_BUTTON_B4) r |= 0x02;             // X
    if (b & JP_BUTTON_B1) r |= 0x04;             // B
    if (b & JP_BUTTON_B2) r |= 0x08;             // A
    if (b & JP_BUTTON_R1) r |= 0x40;
    if (P.st.zr)          r |= 0x80;
    if (b & JP_BUTTON_S1) m |= 0x01;             // -
    if (b & JP_BUTTON_S2) m |= 0x02;             // +
    if (b & JP_BUTTON_R3) m |= 0x04;
    if (b & JP_BUTTON_L3) m |= 0x08;
    if (b & JP_BUTTON_A1) m |= 0x10;             // Home
    if (b & JP_BUTTON_A2) m |= 0x20;             // Capture
    if (b & JP_BUTTON_DD) l |= 0x01;
    if (b & JP_BUTTON_DU) l |= 0x02;
    if (b & JP_BUTTON_DR) l |= 0x04;
    if (b & JP_BUTTON_DL) l |= 0x08;
    if (b & JP_BUTTON_L1) l |= 0x40;
    if (P.st.zl)          l |= 0x80;
    o[1] = r; o[2] = m; o[3] = l;
    pack_stick(&o[4], P.st.lx, P.st.ly);
    pack_stick(&o[7], P.st.rx, P.st.ry);
}

static uint8_t* enqueue(void)
{
    if (P.qn == REPLY_QUEUE) { P.qh = (P.qh + 1) % REPLY_QUEUE; P.qn--; }
    uint8_t* r = P.q[(P.qh + P.qn) % REPLY_QUEUE];
    P.qn++;
    memset(r, 0, SWPRO_REPORT_SIZE);
    return r;
}

static void build_identify(uint8_t* r)
{
    r[0] = 0x81; r[1] = 0x01; r[3] = 0x03;       // 0x03 = Pro Controller
    for (int i = 0; i < 6; i++) r[4 + i] = P.mac[5 - i];
}

static uint8_t spi_byte(uint32_t a)
{
    if (a >= 0x6000 && a < 0x6000 + sizeof(factory_spi)) return factory_spi[a - 0x6000];
    if (a >= 0x8000 && a < 0x8100) return P.user_cal[a - 0x8000];
    return 0xff;
}

static void subcommand(const uint8_t* d, uint16_t len)
{
    if (len < 11) return;
    const uint8_t cmd = d[10], arg0 = len > 11 ? d[11] : 0;
    uint8_t* r = enqueue();
    r[0] = 0x21; r[1] = P.counter++;
    fill_input(&r[2]);
    r[12] = 0x09;
    r[13] = 0x80; r[14] = cmd;
    switch (cmd) {
    case 0x01: r[13] = 0x81; r[15] = 0x03; break;             // pairing
    case 0x02:                                                 // device info
        r[13] = 0x82;
        r[15] = 0x04; r[16] = 0x91; r[17] = 0x03; r[18] = 0x02;
        memcpy(&r[19], P.mac, 6);
        r[25] = 0x01; r[26] = 0x02;
        break;
    case 0x00: r[15] = 0x03; break;
    case 0x04: r[13] = 0x83; break;                            // trigger times
    case 0x10:                                                 // SPI read
    case 0x11: {                                               // SPI write
        if (len < 16) break;
        uint32_t addr = d[11] | (uint32_t)d[12] << 8 | (uint32_t)d[13] << 16 | (uint32_t)d[14] << 24;
        uint8_t n = d[15];
        if (cmd == 0x10) {
            if (n > 0x1D) n = 0x1D;
            r[13] = 0x90;
            memcpy(&r[15], &d[11], 4);
            r[19] = n;
            for (uint8_t i = 0; i < n; i++) r[20 + i] = spi_byte(addr + i);
        } else {
            for (uint8_t i = 0; i < n && 16 + i < len; i++)
                if (addr + i >= 0x8000 && addr + i < 0x8100) P.user_cal[addr + i - 0x8000] = d[16 + i];
        }
        break;
    }
    case 0x30: P.leds = arg0; break;
    case 0x31: r[13] = 0xB0; r[15] = P.leds; break;
    case 0x40: P.imu_on = arg0 != 0; break;
    case 0x48:
        P.vib_on = arg0 != 0;
        if (!P.vib_on) P.rl = P.rr = 0;
        break;
    case 0x43: r[13] = 0xC0; r[15] = arg0; r[16] = len > 12 ? d[12] : 0; break;
    case 0x50: r[13] = 0xD0; r[15] = 0x83; r[16] = 0x06; break; // battery voltage
    default: break;
    }
}

// Amplitude index 0..100 -> 0..255 (piecewise logarithmic table, public docs).
static uint8_t amp_u8(uint8_t code)
{
    if (!code) return 0;
    if (code > 100) code = 100;
    uint32_t amp, mul; uint8_t start;
    if (code < 16)      { amp = code == 1 ? 8 : 12; start = code == 1 ? 1 : 2; mul = 77936; }
    else if (code < 32) { amp = 117; start = 16; mul = 68438; }
    else                { amp = 230; start = 32; mul = 66971; }
    for (uint8_t i = start; i < code; i++) amp = (amp * mul + 0x8000u) >> 16;
    if (amp > 1003) amp = 1003;
    return (uint8_t)((amp * 255u + 501u) / 1003u);
}

// Decode one actuator. Returns false for the packed multi-sample formats, whose
// amplitudes are relative codes we don't model: caller keeps the last level and
// it expires via RUMBLE_STALE_MS.
static bool actuator(const uint8_t* d, uint8_t* out)
{
    if (!(d[0] | d[1] | d[2] | d[3])) { *out = 0; return true; }
    if ((d[3] >> 6) != 1) return false;
    uint8_t hi = amp_u8((d[1] & 0xfe) >> 1);
    uint8_t lo = amp_u8((uint8_t)(2 * (d[3] - 0x40) + (d[2] >> 7)));
    *out = hi > lo ? hi : lo;
    return true;
}

static void rumble(const uint8_t* d, uint16_t len, uint32_t now)
{
    if (len < 10 || !P.vib_on) return;
    bool l = actuator(&d[2], &P.rl), r = actuator(&d[6], &P.rr);
    if (l || r) P.rumble_ms = now;
}

void swpro_get_rumble(uint32_t now, uint8_t* l, uint8_t* r)
{
    if (now - P.rumble_ms > RUMBLE_STALE_MS) P.rl = P.rr = 0;
    *l = P.rl; *r = P.rr;
}

void swpro_handle_output(const uint8_t* d, uint16_t len, uint32_t now)
{
    if (len < 2) return;
    if (d[0] == 0x80) {
        uint8_t* r;
        switch (d[1]) {
        case 0x01: r = enqueue(); build_identify(r); break;
        case 0x02:
        case 0x03: r = enqueue(); r[0] = 0x81; r[1] = d[1]; break;
        case 0x04: P.streaming = true; break;    // USB-only, no reply expected
        default: break;                          // 0x05/0x06: keep streaming
        }
    } else if (d[0] == 0x01) {
        rumble(d, len, now);
        subcommand(d, len);
    } else if (d[0] == 0x10) {
        rumble(d, len, now);
    }
}

bool swpro_next_report(uint32_t now, uint8_t out[SWPRO_REPORT_SIZE])
{
    if (P.qn) {
        memcpy(out, P.q[P.qh], SWPRO_REPORT_SIZE);
        P.qh = (P.qh + 1) % REPLY_QUEUE; P.qn--;
        P.identified = true;
        return true;
    }
    memset(out, 0, SWPRO_REPORT_SIZE);
    if (!P.identified) {                          // announce ourselves once
        P.identified = true;
        build_identify(out);
        return true;
    }
    latch_motion(now);
    if (!P.streaming) return false;
    out[0] = 0x30; out[1] = P.counter++;
    fill_input(&out[2]);
    out[12] = 0x09;
    if (P.imu_on && P.have_motion) {
        // Mean rate since the previous report, repeated in all three slots:
        // keeps total rotation exact without depending on sample order.
        for (int k = 0; k < 3; k++) {
            uint8_t* o = &out[13 + 12 * k];
            for (int i = 0; i < 3; i++) {
                o[2*i]   = (uint8_t)P.acc[i];  o[2*i+1] = (uint8_t)((uint16_t)P.acc[i] >> 8);
                o[6+2*i] = (uint8_t)P.gyr[i];  o[7+2*i] = (uint8_t)((uint16_t)P.gyr[i] >> 8);
            }
        }
    }
    return true;
}
