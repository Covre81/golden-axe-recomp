#pragma once
#include <stddef.h>
#include <stdint.h>

#define GA_HD_PACK_MAX_ENTRIES 1024u
#define GA_HD_PACK_TILE_BYTES 32u

uint32_t goldenaxe_hd_pack_crc32(const uint8_t *data, size_t len);
int goldenaxe_hd_pack_load(const char *path);
void goldenaxe_hd_pack_reset(void);
void goldenaxe_hd_pack_set_enabled(int enabled);
int goldenaxe_hd_pack_enabled(void);
unsigned goldenaxe_hd_pack_count(void);
/* Retorna 1 e copia 32 bytes se tile+crc casarem. Nunca escreve em VRAM/guest. */
int goldenaxe_hd_pack_find(uint16_t tile, uint32_t crc, uint8_t out[GA_HD_PACK_TILE_BYTES]);
