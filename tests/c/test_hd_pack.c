#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "genesis_runtime.h"
#include "video/genesis_vdp.h"
#include "video/genesis_dac.h"
#include "goldenaxe_video.h"
#include "goldenaxe_hd_pack.h"

uint8_t g_ram[0x010000];
uint8_t g_rom[0x400000];
M68KState g_cpu;

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)

static uint16_t rd16le(const uint8_t *p){ return (uint16_t)(p[0] | (p[1] << 8)); }
static void wr16be(uint8_t *p, uint16_t v){ p[0]=(uint8_t)(v>>8); p[1]=(uint8_t)v; }
static void wr16le(uint8_t *p, uint16_t v){ p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
static void wr32le(uint8_t *p, uint32_t v){ p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); p[2]=(uint8_t)(v>>16); p[3]=(uint8_t)(v>>24); }

static void setup(GVDP *v)
{
    memset(v,0,sizeof *v);
    memset(g_ram,0,sizeof g_ram);
    for (int i = 0; i < 64; ++i) v->cram[i] = (uint16_t)i; /* argb distinto por indice no stub */
    /* Tile 0x434, paleta 1: attr=0x434. Original: nibble 1. */
    for (int i = 0; i < 32; ++i) v->vram[0x434u*32u + (unsigned)i] = 0x11;
    wr16be(v->vram, 0x434); /* celula (0,0) plano B, base 0 */
    v->reg[2]=8; v->reg[4]=0; v->reg[13]=1; /* ba=0x2000, bb=0 */ v->vsram[0]=0; v->vsram[1]=0;
    goldenaxe_video_reset();
}

static uint32_t pal(GVDP *v, unsigned idx){ return genesis_dac_cram_to_argb(v->cram[idx], GENESIS_DAC_NORMAL); }

static int write_pack(const char *path, uint8_t fill, int corrupt)
{
    uint8_t orig[32]; for (int i=0;i<32;++i) orig[i]=0x11;
    uint8_t hdr[12]={0}, e[40]={0};
    wr32le(hdr, 0x50584147u); wr16le(hdr+4,1); wr16le(hdr+6,1);
    wr16le(e, 0x434); wr32le(e+2, goldenaxe_hd_pack_crc32(orig,32));
    for (int i=0;i<32;++i) e[8+i]=fill;
    FILE *f=fopen(path,"wb"); if(!f) return 0;
    if (corrupt) { fputc(0x47, f); fclose(f); return 1; }
    fwrite(hdr,1,12,f); fwrite(e,1,40,f); fclose(f); return 1;
}

int main(void)
{
    const char *pack = "hd_pack_test.gaxp";
    GVDP v; uint32_t row[320];
    setup(&v);
    CHECK(write_pack(pack, 0x22, 0));
    CHECK(goldenaxe_hd_pack_load(pack));
    CHECK(goldenaxe_hd_pack_count()==1);

    /* A: OFF — zero alteracao */
    goldenaxe_hd_pack_set_enabled(0);
    for (int x=0;x<320;++x) row[x]=pal(&v, 1); /* nibble 1, attr 0x434 */
    uint32_t before[320]; memcpy(before,row,sizeof row);
    goldenaxe_video.overlay_scanline(&v, 0, row, 320);
    CHECK(memcmp(before,row,sizeof row)==0);

    /* B: ON — pixel do plano B vira nibble 2, so na regiao do tile */
    goldenaxe_hd_pack_set_enabled(1);
    goldenaxe_video.overlay_scanline(&v, 0, row, 320);
    CHECK(row[0]==pal(&v, 2));
    CHECK(row[8]==pal(&v, 1)); /* fora do tile: inalterado */

    /* Sprite/plano A por cima: out diferente da cor do plano B -> nao toca */
    row[0]=pal(&v, 0x07);
    goldenaxe_video.overlay_scanline(&v, 0, row, 320);
    CHECK(row[0]==pal(&v, 0x07));

    /* Plano A opaco por cima, MESMA cor do plano B: intacto */
    wr16be(v.vram + 0x2000, 0x434); /* celula (0,0) do plano A (ba=0x2000) */
    for (int x=0;x<320;++x) row[x]=pal(&v, 1);
    goldenaxe_video.overlay_scanline(&v, 0, row, 320);
    CHECK(row[0]==pal(&v, 1));

    /* Scroll hb=8: tile passa a cobrir x=8..15 */
    setup(&v); goldenaxe_hd_pack_load(pack); goldenaxe_hd_pack_set_enabled(1);
    wr16be(v.vram+1026, 8); /* hb = hs+2, hs=1024 */
    for (int x=0;x<320;++x) row[x]=pal(&v, 1);
    goldenaxe_video.overlay_scanline(&v, 0, row, 320);
    CHECK(row[8]==pal(&v, 2));
    CHECK(row[0]==pal(&v, 1));

    /* Pack corrompido (1 byte): fallback limpo, OFF */
    CHECK(write_pack(pack, 0x22, 1));
    goldenaxe_hd_pack_reset();
    CHECK(!goldenaxe_hd_pack_load(pack));
    CHECK(!goldenaxe_hd_pack_enabled());

    /* Pureza: g_ram intocado */
    setup(&v); memset(g_ram, 0x5A, sizeof g_ram);
    goldenaxe_hd_pack_load(pack); goldenaxe_hd_pack_set_enabled(1);
    for (int x=0;x<320;++x) row[x]=pal(&v, 1);
    goldenaxe_video.overlay_scanline(&v, 0, row, 320);
    for (unsigned i=0;i<sizeof g_ram;++i) CHECK(g_ram[i]==0x5A);

    remove(pack);
    if (fails) { printf("%d FAIL\n", fails); return 1; }
    printf("OK\n"); return 0;
}
