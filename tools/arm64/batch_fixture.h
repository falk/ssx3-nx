#include <stdio.h>
/* Capture each draw before deko3d consumes it. Simulate only the linear
 * upload allocator and the primitive restart switch. */
enum { UP = 64 << 20 };
struct VkrContext {
    DrawBatch batch;
    bool batching, batch_raw;
    unsigned merged_frame, cmd, raw_draws, raw_bytes, raw_max, raw_fail, used;
    uint8_t cpu[4096];
};
static unsigned submissions, last_count, last_slots;
static bool restart;
static uint16_t submitted[2048];
static void begin(VkrContext *c) {}
static unsigned reserve(VkrContext *c, unsigned size, unsigned align)
{
    unsigned off = (c->used + align - 1) & ~(align - 1);
    if (off + size > sizeof c->cpu) return UINT32_MAX;
    c->used = off + size;
    return off;
}
static void dkCmdBufSetPrimitiveRestart(unsigned cmd, bool enable, unsigned index)
{
    if (enable && index != UINT16_MAX) __builtin_trap();
    restart = enable;
}
static int draw(VkrContext *c, const void *v, unsigned bytes, unsigned stride, const uint32_t *idx,
                unsigned n, const VkrDrawState *s, unsigned slots)
{
    if (n > 2048 || !s->indices16) __builtin_trap();
    if (s->indices16 == c->batch.indices) {
        bool needs_restart = false;
        for (unsigned i = 0; i < n; ++i)
            if (s->indices16[i] == UINT16_MAX) needs_restart = true;
        if (restart != needs_restart) __builtin_trap();
    }
    memcpy(submitted, s->indices16, n * sizeof(*submitted));
    last_slots = slots;
    last_count = n;
    submissions++;
    return 1;
}
