/* Stub de video/genesis_vdp.h: so os campos de GVDP que o renderer le.
 * Ajuste sobre o rascunho q74: vram e array inline (como no GVDP real),
 * nao ponteiro; vsram e uint16_t; reg e uint8_t. */
#ifndef GENESIS_VDP_STUB_H
#define GENESIS_VDP_STUB_H
#include <stdint.h>
typedef struct GVDP {
    uint8_t vram[65536];
    uint16_t cram[64];
    uint16_t vsram[64];
    uint8_t reg[32];
} GVDP;
#endif