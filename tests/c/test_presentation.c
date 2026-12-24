/* T-M5-6: interpolacao de apresentacao do Golden Axe e somente do host.
 * Compila game/goldenaxe_video.c real contra os stubs em tests/c/stub. */
#include "game_video.h"
#include "goldenaxe_video.h"
#include "genesis_runtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

M68KState g_cpu;
uint8_t g_rom[0x400000];
uint8_t g_ram[0x010000];

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

static uint32_t fnv(const void *p, size_t n)
{
    const uint8_t *b = (const uint8_t *)p; uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 16777619u; }
    return h;
}
static uint32_t guest_hash(void)
{
    uint32_t h = fnv(g_ram, sizeof g_ram);
    return h * 16777619u ^ fnv(&g_cpu, sizeof g_cpu);
}

enum { W = 8, H = 4, STRIDE = 12, IMG = STRIDE * H };

static void capture_frame(uint32_t v)
{
    uint32_t row[W];
    for (int x = 0; x < W; ++x) row[x] = v;
    for (int y = 0; y < H; ++y)
        goldenaxe_video.presentation_capture(NULL, y, row, W, 320, NULL);
}
static void fill(uint32_t *p, uint32_t v) { for (int i = 0; i < IMG; ++i) p[i] = v; }
static int all_rows(const uint32_t *img, uint32_t v)
{
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
            if (img[y * STRIDE + x] != v) return 0;
    return 1;
}

int main(void)
{
    const GameVideo *gv = &goldenaxe_video;
    uint32_t img[IMG];
    uint32_t before;

    for (unsigned i = 0; i < sizeof g_ram; ++i) g_ram[i] = (uint8_t)(i * 7u);
    memset(&g_cpu, 0x5A, sizeof g_cpu);
    before = guest_hash();

    /* 1. ponteiros ligados (RED antes de T-M5-6) */
    CHECK(gv->presentation_configure != NULL);
    CHECK(gv->presentation_capture != NULL);
    CHECK(gv->interpolate != NULL);
    CHECK(gv->presentation_reset != NULL);
    CHECK(gv->presentation_state_save != NULL);
    CHECK(gv->presentation_state_load != NULL);
    if (failures) { printf("FALHOU %d (ponteiros de apresentacao ausentes)\n", failures); return 1; }

    /* 2. default OFF: sem presentation_configure(1) nada interpola */
    capture_frame(0xFF000000u);
    capture_frame(0xFF000000u);
    capture_frame(0xFF000000u);
    fill(img, 0xDEADBEEFu);
    CHECK(gv->interpolate(0.5, img, STRIDE, H) == 0);
    CHECK(img[0] == 0xDEADBEEFu);

    gv->presentation_configure(1);

    /* historico: quadro A (preto), quadro B (preto), quadro C (branco) */
    capture_frame(0xFF000000u);   /* A */
    capture_frame(0xFF000000u);   /* B: fecha A */
    capture_frame(0xFF101010u);   /* C: fecha B; apresentado = C, anterior = B */

    /* 3. alpha 0 -> quadro anterior (B, preto) */
    fill(img, 0x12345678u);
    CHECK(gv->interpolate(0.0, img, STRIDE, H) == 1);
    CHECK(all_rows(img, 0xFF000000u));

    /* 4. alpha 1 -> quadro atual: retorna 0 e nao mexe na imagem */
    fill(img, 0xFF111111u);
    CHECK(gv->interpolate(1.0, img, STRIDE, H) == 0);
    for (int i = 0; i < IMG; ++i) CHECK(img[i] == 0xFF111111u);

    /* 5. alpha 0.5 -> mistura real entre B e C */
    fill(img, 0x12345678u);
    CHECK(gv->interpolate(0.5, img, STRIDE, H) == 1);
    CHECK(all_rows(img, 0xFF080808u));

    /* 5b. quadro anterior incompleto (2 linhas) nao pode misturar lixo */
    gv->presentation_reset();
    capture_frame(0xFF000000u);
    {
        uint32_t row[W];
        for (int x = 0; x < W; ++x) row[x] = 0xFF000000u;
        goldenaxe_video.presentation_capture(NULL, 0, row, W, 320, NULL);
        goldenaxe_video.presentation_capture(NULL, 1, row, W, 320, NULL);
    }
    capture_frame(0xFF101010u);   /* fecha o quadro curto de 2 linhas */
    fill(img, 0x12345678u);
    CHECK(gv->interpolate(0.5, img, STRIDE, H) == 0);

    /* 5c. troca de largura descarta historico */
    gv->presentation_reset();
    capture_frame(0xFF000000u);
    capture_frame(0xFF000000u);
    capture_frame(0xFF101010u);
    CHECK(gv->interpolate(0.5, img, STRIDE, H) == 1);
    {
        uint32_t wide[W + 2];
        for (int x = 0; x < W + 2; ++x) wide[x] = 0xFF101010u;
        for (int y = 0; y < H; ++y)
            goldenaxe_video.presentation_capture(NULL, y, wide, W + 2, 320, NULL);
    }
    CHECK(gv->interpolate(0.5, img, STRIDE, H) == 0);
    gv->presentation_reset();
    gv->presentation_configure(1);
    capture_frame(0xFF000000u);
    capture_frame(0xFF000000u);
    capture_frame(0xFF101010u);
    /* 6. corte de cena: proximo quadro totalmente diferente nao mistura */
    capture_frame(0xFFFFFFFFu);   /* D branco: fecha C -> corte de cena */
    fill(img, 0x12345678u);
    CHECK(gv->interpolate(0.5, img, STRIDE, H) == 0);

    /* 7. reset limpa historico */
    capture_frame(0xFF000000u);
    capture_frame(0xFF000000u);
    fill(img, 0x12345678u);
    CHECK(gv->interpolate(0.5, img, STRIDE, H) == 1);
    gv->presentation_reset();
    CHECK(gv->interpolate(0.5, img, STRIDE, H) == 0);

    /* 8. save/load: apply=0 valida sem mudar; apply=1 aplica e descarta historico */
    {
        unsigned char blob[64], bad[64], after[64];
        size_t n = gv->presentation_state_save(NULL, 0);
        CHECK(n > 0 && n <= sizeof blob);
        CHECK(gv->presentation_state_save(blob, n) == n);
        memcpy(bad, blob, n); bad[n - 1] ^= 0xFFu;
        CHECK(gv->presentation_state_load(bad, n, 0) == 0);
        CHECK(gv->presentation_state_load(blob, n - 1, 0) == 0);
        CHECK(gv->presentation_state_load(blob, n, 0) == 1);
        CHECK(gv->presentation_state_save(after, n) == n);
        CHECK(memcmp(blob, after, n) == 0);
        capture_frame(0xFF000000u);
        capture_frame(0xFF000000u);
        capture_frame(0xFF000000u);
        CHECK(gv->interpolate(0.5, img, STRIDE, H) == 1);
        gv->presentation_reset();
        CHECK(gv->presentation_state_load(blob, n, 1) == 1);
        CHECK(gv->interpolate(0.5, img, STRIDE, H) == 0);
    }

    /* 9. configure(0) desliga */
    capture_frame(0xFF000000u);
    capture_frame(0xFF000000u);
    capture_frame(0xFF000000u);
    CHECK(gv->interpolate(0.5, img, STRIDE, H) == 1);
    gv->presentation_configure(0);
    capture_frame(0xFF000000u);
    capture_frame(0xFF000000u);
    capture_frame(0xFF000000u);
    CHECK(gv->interpolate(0.5, img, STRIDE, H) == 0);

    /* 10. pureza: nada acima escreveu em RAM ou CPU do guest */
    CHECK(guest_hash() == before);

    if (failures) { printf("FALHOU %d verificacao(oes)\n", failures); return 1; }
    printf("OK test_presentation\n");
    return 0;
}