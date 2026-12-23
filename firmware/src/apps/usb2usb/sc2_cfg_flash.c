// sc2_cfg_flash.c - two alternating flash sectors, newest valid copy wins, so a
// power cut during a save falls back to the previous settings.
// SPDX-License-Identifier: Apache-2.0
#include "sc2_cfg.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "pico/flash.h"
#include <string.h>

#define MAGIC 0x32435353u   // "SSC2"
// Below the sectors used by the base firmware (last 6 * 4 KB).
#define BASE  (PICO_FLASH_SIZE_BYTES - 16 * FLASH_SECTOR_SIZE)

typedef struct { uint32_t magic, seq; uint16_t len, pad; uint32_t crc; sc2_cfg_t cfg; } rec_t;
static union { rec_t r; uint8_t page[FLASH_PAGE_SIZE]; } buf;
static uint32_t s_seq; static int s_cur = -1;

static const rec_t* slot(int i) { return (const rec_t*)(XIP_BASE + BASE + i * FLASH_SECTOR_SIZE); }

static uint32_t crc32(const void* d, uint32_t n)
{
    const uint8_t* p = d; uint32_t c = ~0u;
    while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & -(c & 1)); }
    return ~c;
}
static bool good(const rec_t* r)
{
    static sc2_cfg_t tmp;
    return r->magic == MAGIC && r->len <= sizeof(sc2_cfg_t) && r->crc == crc32(&r->cfg, r->len) &&
           sc2_cfg_upgrade(&tmp, (const uint8_t*)&r->cfg, r->len);
}

void sc2_cfg_load(void)
{
    sc2_cfg_defaults(&sc2_cfg);
    for (int i = 0; i < 2; i++) {
        const rec_t* r = slot(i);
        if (good(r) && (s_cur < 0 || (int32_t)(r->seq - s_seq) > 0)) { s_cur = i; s_seq = r->seq; }
    }
    if (s_cur >= 0) sc2_cfg_upgrade(&sc2_cfg, (const uint8_t*)&slot(s_cur)->cfg, slot(s_cur)->len);
}

static void __no_inline_not_in_flash_func(program)(void* arg)
{
    uint32_t off = BASE + (uint32_t)(uintptr_t)arg * FLASH_SECTOR_SIZE;
    flash_range_erase(off, FLASH_SECTOR_SIZE);
    flash_range_program(off, buf.page, FLASH_PAGE_SIZE);
}

bool sc2_cfg_save(void)
{
    if (!sc2_cfg_valid(&sc2_cfg)) return false;
    int dst = s_cur == 0 ? 1 : 0;
    memset(&buf, 0xff, sizeof(buf));
    buf.r = (rec_t){ .magic = MAGIC, .seq = s_seq + 1, .len = sizeof(sc2_cfg_t),
                     .crc = crc32(&sc2_cfg, sizeof(sc2_cfg)), .cfg = sc2_cfg };
    if (flash_safe_execute(program, (void*)(uintptr_t)dst, 1000) != PICO_OK) return false;
    if (!good(slot(dst)) || memcmp(&slot(dst)->cfg, &sc2_cfg, sizeof(sc2_cfg))) return false;
    s_cur = dst; s_seq++;
    return true;
}
