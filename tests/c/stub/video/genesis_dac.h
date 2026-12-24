#ifndef GENESIS_DAC_STUB_H
#define GENESIS_DAC_STUB_H
#include <stdint.h>
#define GENESIS_DAC_NORMAL 0
static inline uint32_t genesis_dac_cram_to_argb(uint16_t c, int mode)
{ (void)mode; return ((uint32_t)(c & 31u) << 16) | ((uint32_t)((c >> 5) & 31u) << 8) | ((c >> 10) & 31u); }
#endif