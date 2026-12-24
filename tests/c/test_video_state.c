/* T-M5-0.1 / T-M5-2 / T-M5-3: o renderer de video nao pode escrever em
 * estado do guest fora do shift opcional, e o default precisa ser nao
 * mutante. Compila goldenaxe_video.c e goldenaxe_options.c reais contra
 * stubs minimos (tests/c/stub).
 *
 * argv[1] = diretorio com goldenaxe-video.ini (sem spawn_range)
 * argv[2] = .video_default lido de goldenaxe_spec.c
 * argv[3] = "red" para exigir que o default AINDA seja mutante (prova RED
 *           antes da correcao do default); omitido = exige default puro.
 */
#include "goldenaxe_video.h"
#include "genesis_runtime.h"
#include "video/genesis_vdp.h"
#include "goldenaxe_options.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

M68KState g_cpu;
uint8_t g_rom[0x400000];
uint8_t g_ram[0x010000];
static int s_fail;
static const char *s_boot_spawn;

#define CHECK(cond, ...) do { if (!(cond)) { printf("FALHOU: "); printf(__VA_ARGS__);     printf(" (linha %d)\n", __LINE__); ++s_fail; } } while (0)

static void reset_guest(void)
{
    memset(g_ram, 0, sizeof g_ram);
    memset(g_rom, 0, sizeof g_rom);
    memset(&g_cpu, 0, sizeof g_cpu);
    goldenaxe_video_reset();
}

/* Entidade em 0xD000 com X fora da borda nativa: 464 -> x = 336. */
static void place_entity(int x)
{
    g_cpu.A[0] = 0xD000u;
    g_ram[0xD000] = 1;
    g_ram[0xD01C] = (uint8_t)(x >> 8);
    g_ram[0xD01D] = (uint8_t)x;
}

static void hash_ram(uint64_t *h)
{
    *h = 1469598103934665603ULL;
    for (unsigned i = 0; i < sizeof g_ram; ++i) { *h ^= g_ram[i]; *h *= 1099511628211ULL; }
}

/* Plano B espelhando o terreno: qualify_scene passa e s_wide=1. */
static void fill_wide_vdp(GVDP *v)
{
    unsigned base = (v->reg[4] & 7u) << 13;
    for (int cy = 0; cy < 28; ++cy)
        for (int cx = 0; cx < 40; ++cx) {
            unsigned cell = (unsigned)(cy * 64 + cx);
            v->vram[base + cell * 2u] = 0x12;
            v->vram[base + cell * 2u + 1u] = 0x34;
        }
}

static void prime_map(void)
{
    /* map_width = 0x0300 + 320 = 1088 */
    g_ram[0xC228] = 0x03; g_ram[0xC229] = 0x00;
    /* dicionario de blocos em $FFF000 (RAM do guest): todas as 4 words = 0x1234 */
    g_ram[0xC214] = 0x00; g_ram[0xC215] = 0xFF; g_ram[0xC216] = 0xF0; g_ram[0xC217] = 0x00;
    for (unsigned i = 0; i < 8; ++i) g_ram[0xF000 + i] = (i & 1u) ? 0x34 : 0x12;
    /* mapa em $FF4000 ja e 0: bloco 0 */
}

/* T-M5-3: centro nativo de 320 px fica pixel-exato e a origem coincide com
 * o centro quando a camera permite; HUD de Plane A e copiado do quadro nativo. */
static void check_geometry(const char *mode, int expect_w)
{
    uint32_t native[320], out[1024];
    GVDP v;
    GoldenAxeVideoGeometry geo;
    int center;

    reset_guest();
    goldenaxe_video_set_spawn("original");
    CHECK(goldenaxe_video.configure(mode) == 1, "configure(%s) falhou", mode);
    CHECK(goldenaxe_video.width(0, 0, 320, 224) == expect_w,
          "%s: largura esperada %d, veio %d", mode, expect_w, goldenaxe_video.width(0, 0, 320, 224));
    prime_map();
    memset(&v, 0, sizeof v);
    v.reg[1] = 64; v.reg[16] = 0x11;
    fill_wide_vdp(&v);
    for (int i = 0; i < 320; ++i) native[i] = 0xFF000000u | (uint32_t)(i * 0x010101u);
    for (int i = 0; i < 1024; ++i) out[i] = 0xDEADBEEFu;
    goldenaxe_video.scanline(&v, 0, native, 320, out, expect_w);
    goldenaxe_video.scanline(&v, 40, native, 320, out, expect_w);
    goldenaxe_video_geometry(&geo);
    CHECK(geo.wide == 1, "%s: cenario deveria qualificar wide=1, veio %d", mode, geo.wide);
    CHECK(geo.width == expect_w, "%s: geometry.width %d != %d", mode, geo.width, expect_w);
    center = (expect_w - 320) / 2;
    CHECK(geo.origin == center,
          "%s: origem %d != centro (w-nw)/2 = %d", mode, geo.origin, center);
    /* A ultima scanline desenhada (40) deve manter o nucleo nativo pixel-exato
     * quando a camera esta alinhada (copy == origin == center). */
    if (geo.origin == center) {
        int same = memcmp(out + center, native, 320 * sizeof *out) == 0;
        CHECK(same, "%s: nucleo nativo de 320 px nao ficou pixel-exato no centro %d", mode, center);
    }
    /* Margens nao podem ficar com o sentinela nao escrito. */
    CHECK(out[0] != 0xDEADBEEFu && out[expect_w - 1] != 0xDEADBEEFu,
          "%s: margem nao foi escrita", mode);
}

int main(int argc, char **argv)
{
    const char *ini_dir = argc > 1 ? argv[1] : NULL;
    const char *spec_default = argc > 2 ? argv[2] : "off";
    int expect_red = argc > 3 && !strcmp(argv[3], "red");
    uint32_t out[640];
    GVDP v;
    uint64_t h0, h1;
    GoldenAxeVideoGeometry geo;

    s_boot_spawn = goldenaxe_video_spawn_mode();
    /* --- T-M5-3: accessor existe e le so --- */
    reset_guest();
    goldenaxe_video_geometry(&geo);
    CHECK(geo.enabled == 0, "geometry.enabled inicial deveria ser 0");
    CHECK(geo.width == 320, "geometry.width inicial deveria ser 320, veio %d", geo.width);
    CHECK(!strcmp(geo.spawn_mode, goldenaxe_video_spawn_mode()), "spawn_mode diverge do accessor");

    /* --- T-M5-1: o default do GameSpec precisa ser off --- */
    CHECK(!strcmp(spec_default, "off"),
          "goldenaxe_spec.c .video_default = %s, esperado off", spec_default);
    CHECK(goldenaxe_video.configure(spec_default) == 1, "configure(%s) falhou", spec_default);
    CHECK(goldenaxe_video.enabled() == 0, "video deveria nascer desligado");
    CHECK(goldenaxe_video.width(0, 0, 320, 224) == 0, "width() deveria retornar 0 com video off");

    /* --- T-M5-0.1 caso 1: o detector enxerga a escrita --- */
    reset_guest();
    goldenaxe_video_set_spawn("expanded");
    CHECK(goldenaxe_video.configure("21:9") == 1, "configure(21:9) falhou");
    CHECK(goldenaxe_video.width(0, 0, 320, 224) == 523, "largura 21:9 esperada 523, veio %d",
          goldenaxe_video.width(0, 0, 320, 224));
    place_entity(464);
    goldenaxe_video_hook(0x0139EAu);
    CHECK(g_ram[0xD01C] == 0x02 && g_ram[0xD01D] == 0x35,
          "detector cego: esperado 0x0235, veio %02X%02X", g_ram[0xD01C], g_ram[0xD01D]);

    /* --- T-M5-0.1 caso 2: pureza sob o default shipped --- */
    reset_guest();
    goldenaxe_video_set_spawn(s_boot_spawn);
    goldenaxe_video.configure("21:9");
    goldenaxe_video.width(0, 0, 320, 224);
    place_entity(464);
    hash_ram(&h0);
    goldenaxe_video_hook(0x0139EAu);
    hash_ram(&h1);
    if (expect_red) {
        CHECK(h0 != h1, "prova RED falhou: default ainda puro (modo=%s)",
              goldenaxe_video_spawn_mode());
        if (h0 != h1) printf("RED observado: default mutante (modo=%s)\n", goldenaxe_video_spawn_mode());
    } else {
        CHECK(h0 == h1, "default mutante: g_ram mudou com spawn default (modo=%s)",
              goldenaxe_video_spawn_mode());
    }

    /* --- T-M5-0.1 caso 3: video off barra a escrita mesmo com expanded --- */
    reset_guest();
    goldenaxe_video_set_spawn("expanded");
    goldenaxe_video.configure("off");
    place_entity(464);
    hash_ram(&h0);
    goldenaxe_video_hook(0x0139EAu);
    hash_ram(&h1);
    CHECK(h0 == h1, "g_ram mudou com video off");

    /* --- T-M5-0.1 caso 4: captura e apresentacao nao tocam guest --- */
    reset_guest();
    goldenaxe_video_set_spawn("original");
    goldenaxe_video.configure("16:9");
    goldenaxe_video.width(0, 0, 320, 224);
    prime_map();
    memset(&v, 0, sizeof v);
    v.reg[1] = 64; v.reg[16] = 0x11;
    fill_wide_vdp(&v);
    g_cpu.A[0] = 0xD000u; g_ram[0xD000] = 1;
    g_ram[0xD018] = 0x01; g_ram[0xD019] = 0x00;
    g_ram[0xD01C] = 0x01; g_ram[0xD01D] = 0x40;
    g_ram[0xD020] = 0x00; g_ram[0xD021] = 0x00;
    hash_ram(&h0);
    goldenaxe_video_hook(0x00B8BEu);
    goldenaxe_video_hook(0x0139EAu);
    goldenaxe_video.scanline(&v, 0, out, 320, out, 523);
    goldenaxe_video.scanline(&v, 112, out, 320, out, 523);
    hash_ram(&h1);
    CHECK(h0 == h1, "capture/apresentacao escreveram em g_ram");
    goldenaxe_video_geometry(&geo);
    CHECK(geo.wide == 1, "cenario qualificado deveria ter wide=1, veio %d", geo.wide);
    CHECK(geo.width == 398, "largura 16:9 esperada 398, veio %d", geo.width);

    /* --- T-M5-3: geometria HUD-safe 16:9 e 21:9 --- */
    check_geometry("16:9", 398);
    check_geometry("21:9", 523);

    /* --- T-M5-2b: load_settings sem spawn_range no ini --- */
    if (ini_dir) {
        char path[1024];
        snprintf(path, sizeof path, "%s/goldenaxe-video.ini", ini_dir);
        goldenaxe_load_settings(path);
        if (expect_red) {
            CHECK(!strcmp(goldenaxe_video_spawn_mode(), "expanded"),
                  "prova RED 2b falhou: ini sem spawn_range nao voltou expanded, veio %s",
                  goldenaxe_video_spawn_mode());
        } else {
            CHECK(!strcmp(goldenaxe_video_spawn_mode(), "original"),
                  "ini sem spawn_range deveria resultar em original, veio %s",
                  goldenaxe_video_spawn_mode());
        }
        /* Quem ja salvou expanded continua expanded. */
        {
            char ini[1100];
            FILE *f;
            snprintf(ini, sizeof ini, "%s/goldenaxe-video.ini", ini_dir);
            f = fopen(ini, "w");
            if (f) { fputs("spawn_range=expanded\n", f); fclose(f); }
            goldenaxe_load_settings(ini);
            CHECK(!strcmp(goldenaxe_video_spawn_mode(), "expanded"),
                  "ini com spawn_range=expanded deveria continuar expanded, veio %s",
                  goldenaxe_video_spawn_mode());
        }
    }

    if (s_fail) { printf("FALHOU %d verificacao(oes)\n", s_fail); return 1; }
    printf("OK test_video_state\n");
    return 0;
}