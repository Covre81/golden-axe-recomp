#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "m68k_decoder.h"
#include "m68k_timing.h"

static int g_fail = 0;

static void check_mul(M68KMnemonic mn, uint16_t w0, int src_ea, uint16_t imm, unsigned want, const char *label)
{
    M68KInstr ins;
    memset(&ins, 0, sizeof(ins));
    ins.mnemonic = mn;
    ins.size = M68K_SIZE_W;
    ins.src_ea = src_ea;
    ins.words[0] = w0;
    if (src_ea == 0x3C) {
        ins.words[1] = imm;
        ins.word_count = 2;
    } else {
        ins.word_count = 1;
    }
    unsigned got = m68k_68000_nominal_cycles(&ins);
    if (got != want) {
        fprintf(stderr, "FAIL %s: got=%u want=%u\n", label, got, want);
        g_fail++;
    }
}

int main(void)
{
    /* Static immediate MULS.W #imm, D0 (0xC1FC): 38 + 2*transitions(imm<<1) + 4 */
    check_mul(MN_MULS, 0xC1FCu, 0x3C, 0x0014u, 50u, "MULS.W #$0014,D0 ($5678)");
    check_mul(MN_MULS, 0xC1FCu, 0x3C, 0x0064u, 50u, "MULS.W #$0064,D0 ($5680)");
    check_mul(MN_MULS, 0xC1FCu, 0x3C, 0x0000u, 42u, "MULS.W #$0000,D0");
    check_mul(MN_MULS, 0xC1FCu, 0x3C, 0xFFFFu, 44u, "MULS.W #$FFFF,D0");
    check_mul(MN_MULS, 0xC1FCu, 0x3C, 0x5555u, 74u, "MULS.W #$5555,D0");

    /* Static immediate MULU.W #imm, D0 (0xC0FC): 38 + 2*popcount(imm) + 4 */
    check_mul(MN_MULU, 0xC0FCu, 0x3C, 0x0014u, 46u, "MULU.W #$0014,D0");
    check_mul(MN_MULU, 0xC0FCu, 0x3C, 0x0064u, 48u, "MULU.W #$0064,D0");
    check_mul(MN_MULU, 0xC0FCu, 0x3C, 0x0000u, 42u, "MULU.W #$0000,D0");
    check_mul(MN_MULU, 0xC0FCu, 0x3C, 0xFFFFu, 74u, "MULU.W #$FFFF,D0");

    /* Non-immediate EAs keep documented average-operand policy: 38 + 16 + ea */
    check_mul(MN_MULS, 0xC1C1u, 0x01, 0x0000u, 54u, "MULS.W D1,D0 (avg)");
    check_mul(MN_MULU, 0xC0C1u, 0x01, 0x0000u, 54u, "MULU.W D1,D0 (avg)");
    check_mul(MN_MULS, 0xC1D0u, 0x10, 0x0000u, 58u, "MULS.W (A0),D0 (avg)");

    if (g_fail) return 1;
    puts("OK: m68k MULU/MULS #imm exact 68000 timing (12/12)");
    return 0;
}
