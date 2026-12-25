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
static void wr32be(uint8_t *p, uint32_t v){ p[0]=(uint8_t)(v>>24); p[1]=(uint8_t)(v>>16); p[2]=(uint8_t)(v>>8); p[3]=(uint8_t)v; }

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

static void setup_wide(GVDP *v)
{
    setup(v);
    memset(g_rom, 0, 0x2000);
    v->vram[0] = v->vram[1] = 0; /* manter tile 0 transparente para Plane A vazio */
    v->reg[1] = 64; v->reg[11] = 0; v->reg[12] = 0; v->reg[16] = 0;
    v->reg[4] = 7;   /* bb=0xE000, fora do tile 0 e de Plane A (0x2000) */
    v->reg[13] = 12; /* hs=0x3000 */
    for (int cell = 0; cell < 1024; ++cell) wr16be(v->vram + 0xE000 + cell * 2, 0x434);
    wr16be(v->vram + 0x3000, 0); /* ha */
    wr16be(v->vram + 0x3002, 0); /* hb */
    /* Block dictionary in ROM at 0x1000: 4 name-table words = 0x434 (BE). */
    wr32be(g_ram + 0xC214, 0x1000u);
    wr16be(g_ram + 0xC210, 0); wr16be(g_ram + 0xC20C, 0); wr16be(g_ram + 0xC228, 0);
    for (int i = 0; i < 4; ++i) wr16be(g_rom + 0x1000 + i * 2, 0x434);
    memset(g_ram + 0x4000, 0, 0x1000);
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

    /* Wide pillarbox: w=400, s_wide==0. Barras pretas intactas; tile no
     * centro [40,360) trocado; guarda de Plano A no centro preservada. */
    setup(&v); goldenaxe_hd_pack_load(pack); goldenaxe_hd_pack_set_enabled(1);
    {
        uint32_t row400[400];
        for (int x = 0; x < 400; ++x) row400[x] = (x >= 40 && x < 360) ? pal(&v, 1) : 0xFF000000u;
        goldenaxe_video.overlay_scanline(&v, 0, row400, 400);
        CHECK(row400[0] == 0xFF000000u);
        CHECK(row400[39] == 0xFF000000u);
        CHECK(row400[360] == 0xFF000000u);
        CHECK(row400[399] == 0xFF000000u);
        CHECK(row400[40] == pal(&v, 2));
        CHECK(row400[47] == pal(&v, 2));
        CHECK(row400[48] == pal(&v, 1));
        wr16be(v.vram + 0x2000, 0x434);
        for (int x = 0; x < 400; ++x) row400[x] = (x >= 40 && x < 360) ? pal(&v, 1) : 0xFF000000u;
        goldenaxe_video.overlay_scanline(&v, 0, row400, 400);
        CHECK(row400[40] == pal(&v, 1));
        CHECK(row400[0] == 0xFF000000u);
    }

    /* Wide ativo (s_wide==1): scanline() + overlay_scanline() em w=400 (16:9) e w=524 (21:9).
     * Troca tanto na janela nativa quanto nas margens de terreno; preserva Plane A,
     * guarda de cor/sprite e pureza de g_ram/VRAM. */
    {
        uint32_t native[320], row400[400], row524[524];
        static uint8_t ram_before[sizeof g_ram], vram_before[sizeof v.vram];
        setup_wide(&v);
        for (int i = 0; i < 320; ++i) native[i] = pal(&v, 1);
        memcpy(ram_before, g_ram, sizeof g_ram);
        memcpy(vram_before, v.vram, sizeof v.vram);
        goldenaxe_hd_pack_load(pack); goldenaxe_hd_pack_set_enabled(1);
        for (int x = 0; x < 400; ++x) row400[x] = 0xFF000000u;
        goldenaxe_video.scanline(&v, 0, native, 320, row400, 400);
        goldenaxe_video.overlay_scanline(&v, 0, row400, 400);
        CHECK(row400[40] == pal(&v, 2));   /* janela nativa */
        CHECK(row400[0] == pal(&v, 2));    /* margem esquerda (terrain) */
        CHECK(row400[39] == pal(&v, 2));
        CHECK(row400[399] == pal(&v, 2));  /* margem direita (terrain) */
        CHECK(memcmp(ram_before, g_ram, sizeof g_ram) == 0);
        CHECK(memcmp(vram_before, v.vram, sizeof v.vram) == 0);
        /* Plano A opaco sobre a janela nativa e estendido na margem esquerda: intacto */
        wr16be(v.vram + 0x2000, 0x434);
        for (int x = 0; x < 400; ++x) row400[x] = 0xFF000000u;
        goldenaxe_video.scanline(&v, 0, native, 320, row400, 400);
        goldenaxe_video.overlay_scanline(&v, 0, row400, 400);
        CHECK(row400[40] == pal(&v, 1));
        CHECK(row400[0] == pal(&v, 1));
        /* Guarda de cor (sprite/outro pixel): nao toca */
        row400[40] = pal(&v, 0x07);
        goldenaxe_video.overlay_scanline(&v, 0, row400, 400);
        CHECK(row400[40] == pal(&v, 0x07));
        /* w=524 (21:9): center=102, origin=102 */
        setup_wide(&v);
        goldenaxe_hd_pack_load(pack); goldenaxe_hd_pack_set_enabled(1);
        for (int x = 0; x < 524; ++x) row524[x] = 0xFF000000u;
        goldenaxe_video.scanline(&v, 0, native, 320, row524, 524);
        goldenaxe_video.overlay_scanline(&v, 0, row524, 524);
        CHECK(row524[102] == pal(&v, 2));  /* janela nativa */
        CHECK(row524[0] == pal(&v, 2));    /* margem esquerda */
        CHECK(row524[523] == pal(&v, 2));  /* margem direita */
    }

    /* H32 (w < 320): fallback limpo sem tocar buffer */
    setup(&v); goldenaxe_hd_pack_load(pack); goldenaxe_hd_pack_set_enabled(1);
    {
        uint32_t row256[256], ref256[256];
        for (int x = 0; x < 256; ++x) row256[x] = ref256[x] = pal(&v, 1);
        goldenaxe_video.overlay_scanline(&v, 0, row256, 256);
        CHECK(memcmp(ref256, row256, sizeof row256) == 0);
    }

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
