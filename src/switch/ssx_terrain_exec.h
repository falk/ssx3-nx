// Included by the NV2A executor. The guest has already selected a single
// opaque triangle strip, one swizzled texture and the constant at slot 46.
#include "ssx_terrain.h"

static uint32_t ssx_exec_patch(const uint32_t *words, uint32_t n)
{
    const SsxPatch *p = (const SsxPatch *)words;
    unsigned count = words[0] ^ SSX_PATCH_TAG;
    if (!count || count > SSX_PATCH_MAX || n != sizeof(*p)/4 + (count + 1)/2)
        return 0;
    memcpy(s_gpu.imm_attr[7], p->immediate, 64);
    memcpy(s_gpu.imm_attr[12], p->immediate + 4, 64);
    s_gpu.imm_used |= 0xf780;
    for (unsigned i = 0; i < 16; ++i) {
        uint32_t fmt = p->formats[i];
        s_gpu.attr[i].offset = dma_resolve(p->offsets[i]);
        s_gpu.attr[i].type = fmt & 15;
        s_gpu.attr[i].size = (fmt >> 4) & 15;
        s_gpu.attr[i].stride = (fmt >> 8) & 255;
    }
    tex_stage_method(0x1b00, p->texture);
    tex_stage_method(0x1b04, p->format);
    tex_stage_method(0x1b4c, 0);
    const uint32_t opaque[4] = {0, 0, 0, 0x3f800000};
    nv2a_vsh_set_constant_load(46);
    nv2a_vsh_constant_words(opaque, 4);
    s_gpu.rc.stage_program = p->program;
    s_gpu.prim = 6;
    s_gpu.imm_count = s_gpu.inline_count = 0;
    s_gpu.idx_count = count;
    memcpy(s_gpu.idx, p->indices, count * 2);
    draw_primitive();
    s_gpu.prim = 0;
    return n;
}
