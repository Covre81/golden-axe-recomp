#include "goldenaxe_hd_pack.h"
#include <stdio.h>
#include <string.h>

/* Bytes: 'G','A','X','P' (LE: 0x50584147). Header 12 bytes:
 * u32 magic, u16 version, u16 count, u32 reserved.
 * Entrada 40 bytes: u16 tile, u32 crc32(tile original, 32 bytes), u32 reserved, 32 bytes tile. */
#define GA_HD_PACK_MAGIC 0x50584147u
#define GA_HD_PACK_VERSION 1u
#define GA_HD_PACK_HEADER_BYTES 12u
#define GA_HD_PACK_ENTRY_BYTES 40u

typedef struct {
    uint16_t tile;
    uint32_t crc;
    uint8_t data[GA_HD_PACK_TILE_BYTES];
} HdEntry;

static HdEntry s_entries[GA_HD_PACK_MAX_ENTRIES];
static unsigned s_count;
static int s_enabled;

uint32_t goldenaxe_hd_pack_crc32(const uint8_t *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)-(int32_t)(crc & 1u));
    }
    return crc ^ 0xFFFFFFFFu;
}

void goldenaxe_hd_pack_reset(void) { s_count = 0; s_enabled = 0; }

void goldenaxe_hd_pack_set_enabled(int enabled) { s_enabled = enabled != 0; }

int goldenaxe_hd_pack_enabled(void) { return s_enabled && s_count > 0; }

unsigned goldenaxe_hd_pack_count(void) { return s_count; }

int goldenaxe_hd_pack_find(uint16_t tile, uint32_t crc, uint8_t out[GA_HD_PACK_TILE_BYTES])
{
    if (!out) return 0;
    for (unsigned i = 0; i < s_count; ++i)
        if (s_entries[i].tile == tile && s_entries[i].crc == crc) {
            memcpy(out, s_entries[i].data, GA_HD_PACK_TILE_BYTES);
            return 1;
        }
    return 0;
}

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int goldenaxe_hd_pack_load(const char *path)
{
    s_count = 0;
    if (!path || !*path) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return 0; }
    long size = ftell(f);
    if (size < (long)GA_HD_PACK_HEADER_BYTES || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return 0; }
    uint8_t hdr[GA_HD_PACK_HEADER_BYTES];
    if (fread(hdr, 1, sizeof hdr, f) != sizeof hdr ||
        rd32(hdr) != GA_HD_PACK_MAGIC || rd16(hdr + 4) != GA_HD_PACK_VERSION) {
        fclose(f);
        return 0;
    }
    unsigned count = rd16(hdr + 6);
    if (count == 0 || count > GA_HD_PACK_MAX_ENTRIES ||
        (uint64_t)size != (uint64_t)GA_HD_PACK_HEADER_BYTES + (uint64_t)count * GA_HD_PACK_ENTRY_BYTES) {
        fclose(f);
        return 0;
    }
    for (unsigned i = 0; i < count; ++i) {
        uint8_t e[GA_HD_PACK_ENTRY_BYTES];
        if (fread(e, 1, sizeof e, f) != sizeof e) { fclose(f); s_count = 0; return 0; }
        s_entries[i].tile = rd16(e);
        s_entries[i].crc = rd32(e + 2);
        memcpy(s_entries[i].data, e + 8, GA_HD_PACK_TILE_BYTES);
    }
    fclose(f);
    s_count = count;
    return 1;
}
