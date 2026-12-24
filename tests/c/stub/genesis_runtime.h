/* Stub minimo de genesis_runtime.h apenas para o teste de unidade do
 * renderer de Golden Axe. Define os simbolos que goldenaxe_video.c consome.
 * O driver Python (test_video_state_purity.py) verifica que cada nome abaixo
 * ainda existe no cabecalho real antes de compilar; se sumir, o teste falha
 * em vez de validar uma ficcao.
 * Ajuste sobre o rascunho q74: g_cpu usa o layout real M68KState (A[8], nao a[8])
 * e g_rom tem o tamanho real 0x400000. */
#ifndef GENESIS_RUNTIME_STUB_H
#define GENESIS_RUNTIME_STUB_H
#include <stdint.h>
typedef struct M68KState {
    uint32_t D[8];
    uint32_t A[8];
    uint16_t SR;
    uint32_t PC;
    uint32_t USP;
} M68KState;
extern M68KState g_cpu;
extern uint8_t g_rom[0x400000];
extern uint8_t g_ram[0x010000];
#endif