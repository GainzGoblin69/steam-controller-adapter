// Steam mode between a fake puck (4 slots) and a fake computer.
#include <stdio.h>
#include <string.h>
#include "usb/usbd/modes/steam_mode.c"
static uint32_t T = 1000; static int fails, linked = 1, links;
uint32_t platform_time_ms(void) { return T; }
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)
// fake controller side
static tuh_xfer_t hx; static tusb_control_request_t hr; static int hbusy, sets, gets, mute; static uint8_t last_set[64], out[64]; static int nout, out_ready = 1, noutlen, lastslot;
bool tuh_vid_pid_get(uint8_t d, uint16_t* v, uint16_t* p) { *v = d == 3 ? 0x28DE : 0x1234; *p = 0x1304; return true; }
bool tuh_hid_itf_get_info(uint8_t d, uint8_t i, tuh_itf_info_t* f) { memset(f, 0, sizeof *f); f->desc.bInterfaceNumber = i + 2; return d == 3 && i < 4; }
bool tuh_hid_mounted(uint8_t d, uint8_t i) { return d == 3 && i < 4; }
uint8_t tuh_hid_interface_protocol(uint8_t d, uint8_t i) { return 0; }
bool tuh_control_xfer(tuh_xfer_t* x) { if (hbusy) return false; hx = *x; hr = *x->setup; hbusy = 1; return true; }
bool tuh_edpt_abort_xfer(uint8_t d, uint8_t e) { hbusy = 0; return true; }
bool tuh_hid_send_report(uint8_t d, uint8_t i, uint8_t id, const void* b, uint16_t n) { if (!out_ready) return false; memcpy(out, b, n); noutlen = n; nout++; return true; }
static void puck(void) { if (!hbusy || mute) return; hbusy = 0; hx.setup = &hr; hx.result = XFER_RESULT_SUCCESS; hx.actual_len = hr.wLength; lastslot = hr.wIndex;
    if (hr.bRequest == 9) { sets++; memcpy(last_set, hx.buffer, 64); } else { gets++; memset(hx.buffer, 0, hr.wLength); hx.buffer[0] = 1; hx.buffer[1] = last_set[1]; hx.buffer[2] = 0x55; }
    hx.complete_cb(&hx); }
// fake computer side
static uint8_t* inb; static int inlen, inbusy, outarmed, stalled, answered; static uint8_t ans[128]; static int anslen; static uint8_t* wr; static tusb_control_request_t wreq;
bool tud_disconnect(void) { linked = 0; return true; } bool tud_connect(void) { linked = 1; links++; return true; }
bool usbd_edpt_open(uint8_t r, tusb_desc_endpoint_t const* d) { return d->bDescriptorType == 5; }
bool usbd_edpt_busy(uint8_t r, uint8_t e) { return inbusy; }
bool usbd_edpt_xfer(uint8_t r, uint8_t e, uint8_t* b, uint16_t n) { if (e == 0x81) { inb = b; inlen = n; inbusy = 1; } else outarmed = 1; return true; }
void dcd_edpt_stall(uint8_t r, uint8_t e) { stalled++; }
bool tud_control_status(uint8_t r, tusb_control_request_t const* q) { return true; }
bool tud_control_xfer(uint8_t r, tusb_control_request_t const* q, void* b, uint16_t n) { if (q->bmRequestType & 0x80) { memcpy(ans, b, n); anslen = n; answered++; } else { wr = b; wreq = *q; } return true; }
static void run(int ms) { while (ms--) { T++; steam_mode.task(); puck(); } }
static void native(int slot, uint32_t b) { uint8_t r[54] = {0x45}; memcpy(r + 2, &b, 4); r[10] = 77; steam_mode_input(3, slot, r, 54); }
static int read_in(void) { if (!inbusy) return 0; inbusy = 0; int n = inlen; inlen = 0; steam_mode.task(); return n; }
static tusb_control_request_t setreq = { .bmRequestType = 0x21, .bRequest = 9, .wValue = 0x301, .wLength = 64 }, getreq = { .bmRequestType = 0xA1, .bRequest = 1, .wValue = 0x301, .wLength = 64 };
static void pcset(uint8_t cmd) { wr = 0; drv_ctl(0, CONTROL_STAGE_SETUP, &setreq); for (int i = 0; i < 700 && !wr; i++) { native(2, 0); run(1); } if (!wr) return; memset(wr, 0, 64); wr[0] = 1; wr[1] = cmd; drv_ctl(0, CONTROL_STAGE_DATA, &wreq); }

int main(void)
{
    uint8_t kb[60] = {5, 1}, ds[372] = {5, 1}; ds[200] = 0x85; ds[201] = 0x42;
    steam_mode.init(); run(5); CHECK(!linked, "hidden with nothing attached");
    steam_mode_mount(7, 0, ds, 372); CHECK(!rdesc_len, "other devices ignored");
    for (int i = 0; i < 4; i++) steam_mode_mount(3, i, ds, 372); steam_mode_mount(3, 4, kb, 60);
    CHECK(rdesc_len == 372, "descriptor copied %d", rdesc_len);
    run(3000); CHECK(!linked && sets > 5, "asks each slot for native reports (%d)", sets);
    native(2, 0x601A0); run(2); CHECK(linked && links == 1, "appears once a controller is on");
    const uint8_t* c = steam_mode.get_config_descriptor(); CHECK((c[2] | c[3] << 8) == 41 && (c[25] | c[26] << 8) == 372, "config");
    CHECK(drv_open(0, (void*)(c + 9), 32) == 32, "opens");
    // buttons held for the mode change stay hidden until released
    native(2, 0x701A0 & ~0x20); run(2); CHECK(read_in() == 54 && !inb[2] && !inb[3] && !(inb[4] & 0xF) && inb[10] == 77, "combo hidden");
    native(2, 0); run(1); read_in(); native(2, 0x10001); run(1); CHECK(read_in() == 54 && inb[0] == 0x45 && inb[2] == 1 && inb[4] == 1, "then buttons pass");
    native(2, 0x60180); run(1); read_in(); CHECK(!inb[2] && !inb[3], "combo hidden mid-game"); native(2, 0); run(1); read_in();
    // requests
    int s0 = sets; pcset(0x83); run(3); CHECK(sets == s0 + 1 && last_set[1] == 0x83 && lastslot == 4, "SET reaches slot (%d)", lastslot);
    answered = 0; drv_ctl(0, CONTROL_STAGE_SETUP, &getreq); CHECK(!answered, "answer waits"); run(4); CHECK(answered == 1 && anslen == 64 && ans[1] == 0x83 && ans[2] == 0x55, "GET answered");
    s0 = sets; pcset(0x87); drv_ctl(0, CONTROL_STAGE_SETUP, &getreq); run(6); CHECK(sets == s0 + 1 && ans[1] == 0x87, "order kept");
    s0 = sets; pcset(0x95); run(5); pcset(0x90); run(5); CHECK(sets == s0, "firmware update commands stopped");
    mute = 1; stalled = answered = 0; drv_ctl(0, CONTROL_STAGE_SETUP, &getreq); for (int i = 0; i < 700; i++) { native(2, 0); run(1); } CHECK(stalled == 2 && !answered, "no answer -> error, not a hang (%d)", stalled); mute = 0;
    pcset(0x83); run(3); drv_ctl(0, CONTROL_STAGE_SETUP, &getreq); run(3); CHECK(answered == 1, "recovers");
    // rumble output, with back-pressure
    out_ready = 0; outarmed = 0; memcpy(out_buf, "\x80\1\2\3\4\5\6\7\x8\x9", 10); drv_xfer(0, 1, XFER_RESULT_SUCCESS, 10); run(3); CHECK(!nout && !outarmed, "waits"); out_ready = 1; run(1); CHECK(nout == 1 && noutlen == 10 && out[0] == 0x80 && outarmed, "rumble sent");
    // Steam running: hands off
    s0 = sets; for (int i = 0; i < 5000; i++) { native(2, 0); run(1); read_in(); } CHECK(sets == s0, "no interference (%d)", sets - s0);
    for (int i = 0; i < 100; i++) native(2, 0); CHECK(qcount <= QUEUE, "bounded"); 
    // desktop mode sneaks back: native reports requested again
    s0 = sets; run(1600); CHECK(sets > s0 && linked, "native asked again");
    uint8_t off[2] = {0x79, 1}; steam_mode_input(3, 1, off, 2); CHECK(linked, "other slot's status ignored"); steam_mode_input(3, 2, off, 2); CHECK(!linked, "controller off -> unplugged");
    native(0, 0); run(2); CHECK(linked && inst == 0, "other controller"); run(5200); CHECK(!linked, "silence -> unplugged");
    native(0, 0); run(2); steam_mode_unmount(3); CHECK(!linked && !rdesc_len, "puck unplugged"); run(100);
    printf(fails ? "%d FAILED\n" : "Steam: all passed\n", fails); return fails != 0;
}
