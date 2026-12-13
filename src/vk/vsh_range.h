#pragma once
#include <stdint.h>

/* Match the operand reads in xbox_vsh.vert. Scan only on program changes.
 * Constant addresses relative to a0 can vary per vertex. */
static inline void vsh_constant_range(const uint32_t *prog, uint32_t n, uint32_t *first, uint32_t *count)
{
    uint32_t lo = 192, end = 0;
    for (uint32_t i = 0; i < n; ++i, prog += 8) {
        uint32_t mac = prog[0] & 15, ilu = (prog[0] >> 4) & 7;
        unsigned reads = (mac != 0) | ((mac == 2 || (mac >= 4 && mac <= 12)) << 1)
                       | ((ilu || mac == 3 || mac == 4) << 2);
        for (unsigned j = 0; j < 3; j++) {
            uint32_t src = prog[2 + j], mux = src & 3;
            if (!(reads & (1u << j)) || mux == 1 || mux == 2)
                continue;
            if (src & (1u << 11)) {
                *first = 0;
                *count = 192;
                return;
            }
            uint32_t ci = (src >> 20) & 255;
            if (ci >= 192) ci = 0;
            if (ci < lo) lo = ci;
            if (ci >= end) end = ci + 1;
        }
    }
    *first = end ? lo : 0;
    *count = end - *first;
}
