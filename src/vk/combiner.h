#pragma once
#include "vkr.h"
#include <string.h>

#define VKR_SPEC_WORDS 39

/* The fragment shader's specialization constants (xbox.frag SPEC, S0..S37):
 * the combiner words that shape the program, so the compiler folds the
 * interpreter away. Words the shader does not read for this state are 0, so
 * they do not make extra pipelines. All 0 = the interpreter (RECOMP_VKR_SPEC=0). */
static inline void vkr_spec_words(int specialized, const VkrDrawState *st, uint32_t *w)
{
    const VkrUniforms *u = &st->u;
    uint32_t n = u->control & 255u, s;
    memset(w, 0, VKR_SPEC_WORDS * sizeof *w);
    if (!specialized)
        return;
    w[0] = 1;
    w[38] = st->alpha_func;
    if (!u->rc_seen) {
        w[36] = u->stage_program & 31u;
        return;
    }
    if (n > 8) n = 8;
    for (s = 0; s < n; s++) {
        w[1 + s] = u->color_icw[s];  w[9 + s] = u->alpha_icw[s];
        w[17 + s] = u->color_ocw[s]; w[25 + s] = u->alpha_ocw[s];
    }
    w[33] = u->final0; w[34] = u->final1;
    w[35] = u->control; w[36] = u->stage_program; w[37] = u->rc_seen;
}
