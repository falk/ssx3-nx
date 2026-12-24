/* ARM64 differential tests. check.py supplies the local implementation
 * and reference functions. The guest RAM here only covers the test data.
 * Build with devkitA64, then use Linux write and exit under qemu-user. */
#include "switch/guest_access.h"

#include "gen/recomp_funcs.h"
#include <arm_neon.h>
#include <stdlib.h>
static uint8_t ram[0x00800000u] __attribute__((aligned(4096)));
uintptr_t g_xbox_pagemap[4096];
uint8_t *g_xbox_ram_host = ram;
uintptr_t g_xbox_contig_host = (uintptr_t)ram - 0x80000000u;
static xbox_guest_ts ctx;
static unsigned r, w;
uint32_t xbox_mmio_read(uint32_t a, int n)
{
    ++r;
    return a;
}
void xbox_mmio_write(uint32_t a, uint32_t v, int n) { ++w; }
void recomp_loop_yield(void) {}
static int native_render_on(void) { return 1; }
void sub_00212388_gen(void) { __builtin_trap(); }
/* Out of buffer space, object deletion and driver initialization would
 * need a full guest environment. No fixture should reach those paths. */
void sub_001FF840(void) { __builtin_trap(); }
void sub_00234E90(void) { __builtin_trap(); }
void sub_00233C70(void) { __builtin_trap(); }
void sub_00234B30(void) { __builtin_trap(); }
void sub_00238140(void) { __builtin_trap(); }
void sub_00234D50(void) { __builtin_trap(); }
static void put(uint32_t value);
static int stream_hit;
#define SSX3_TERRAIN 1
#include "local.h"

/* In-place model transforms must call the original on overlapping inputs. */
static unsigned overlap_count;
void sub_0005A5B0_gen(void)
{
    if (g_ecx != MEM32(g_esp + 4))
        __builtin_trap();
    overlap_count++;
    ref_sub_0005A5B0();
}

static void put(uint32_t value)
{
    char buf[10];
    for (int i = 0; i < 8; i++)
        buf[i] = "0123456789abcdef"[(value >> (28 - 4 * i)) & 15];
    buf[8] = ' ';
    buf[9] = '\n';
    __asm__ volatile("mov x0,#1;mov x1,%0;mov x2,#10;mov x8,#64;svc #0" ::"r"(buf)
                     : "x0", "x1", "x2", "x8", "memory");
}
typedef void (*fn)(void);
#ifdef TEST_SDK
extern void sdk_draw_math(unsigned pc, uint32_t *regs, void *mm, void *xmm, double *st);
extern int sdk_scalars(void);
static void run_sdk(unsigned pc)
{
    uint32_t regs[] = {g_esp, g_eax, g_ecx, g_edx, g_fp_control_word, g_fp_top};
    sdk_draw_math(pc, regs, &g_mm0, &g_xmm0, g_fp_stack);
    /* Legacy fixtures record the published callee frame. The SDK test
     * independently checks that the caller's EBP survived. */
    if (pc == 0x1d720 || pc == 0x1d9d0 || pc == 0x5a5b0 ||
        pc == 0x149a80 || pc == 0x1e7be0 || pc == 0x231470 || pc == 0x23148d)
        g_ebp = g_seh_ebp = g_esp - 4;
    g_esp = regs[0]; g_eax = regs[1]; g_ecx = regs[2]; g_edx = regs[3];
}
#endif
static unsigned seed = 111;
static float rnd(void)
{
    seed = 1664525u * seed + 1013904223u;
    return (int32_t)seed * 0x1p-30f;
}

/* Quaternion operations, trigonometry, matrices and clip tests. */
static fn native_math[] = {sub_0001D720, sub_0001D9D0, sub_0001E4B0, sub_001A2B90,
                           sub_00149A80, sub_001E7BE0, sub_0005A5B0};
static fn lifted_math[] = {ref_sub_0001D720, ref_sub_0001D9D0, ref_sub_0001E4B0, ref_sub_001A2B90,
                           ref_sub_00149A80, ref_sub_001E7BE0, ref_sub_0005A5B0};
struct outcome_math {
    uint32_t regs[11];
    float xmm[32], out[16], args[4];
    double scratch;
};
static void run_math(fn func, struct outcome_math *record, unsigned k, unsigned j, float *values)
{
    memset(&ctx, 0, sizeof ctx);
    g_fp_control_word = 0x7f | ((j & 1) << 9) | ((j & 6) << 9);
    g_fp_top = (j >> 4) & 7;
    g_esp = 0x6fff00;
    unsigned a = 0x500000, b = 0x501000, d = 0x502000;
    if ((j % 5) == 0)
        d = a;
    else if ((j % 5) == 1)
        d = b;
    memcpy(ram + a, values, 64);
    memcpy(ram + b, values + 16, 64);
    memset(ram + 0x502000, 0, 64);
    if (k == 5)
        d = 0x502000;
    memcpy(ram + 0x503000, values + 32, 64);
    g_ecx = a;
    g_eax = g_edx = 0xabbaff33;
    g_esi = d;
    g_edi = d + 4;
    ST32(g_esp + 4, k == 5 ? a : d);
    ST32(g_esp + 8, b);
    ST32(g_esp + 12, 0x503000);
    if (k == 6) {
        d = a;
        ST32(g_esp + 4, (j % 7) ? b : a);
    }
    if (k == 3)
        MEMF(g_esp + 4) = j % 7 ? values[10] * 60 : (int)(j % 39) - 20;
#ifdef TEST_SDK
    if (func == native_math[0]) run_sdk(0x1d720);
    else if (func == native_math[1]) run_sdk(0x1d9d0);
    else if (func == native_math[2]) run_sdk(0x1e4b0);
    else if (func == native_math[6] && j % 7) run_sdk(0x5a5b0);
    else if (func == native_math[4]) run_sdk(0x149a80);
    else if (func == native_math[5]) run_sdk(0x1e7be0);
    else
#endif
        func();
    uint32_t result[] = {g_esp, g_eax,     g_ecx,    g_edx,   g_esi,   g_edi,
                         g_ebp, g_seh_ebp, g_fp_top, g_fp_cc, g_fp_cmp};
    memcpy(record->regs, result, sizeof result);
    if (k == 6) {
        memcpy(record->xmm, &g_xmm0, 128);
        record->scratch = g_fp_stack[(g_fp_top + 7) & 7];
    }
    if (k == 1)
        memcpy(record->xmm, g_xmm0.f, 16);
    memcpy(record->out, ram + d, 64);
    memcpy(record->args, ram + 0x6fff04, 16);
}

static int test_math(void)
{
    MEMF(0x28212c) = 1;
    MEMF(0x282df4) = 2;
    int fail = 0;
    for (unsigned k = 0; k < 7; k++) {
        int count = 0;
        for (unsigned j = 0; j < 32768; j++) {
            float values[48];
            for (int i = 0; i < 48; i++)
                values[i] = rnd();
            struct outcome_math r = {0}, q = {0};
            run_math(lifted_math[k], &r, k, j, values);
            run_math(native_math[k], &q, k, j, values);
            if (memcmp(&r, &q, sizeof r)) {
                if (!count++) {
                    put(k);
                    put(j);
                    for (unsigned l = 0; l < sizeof r / 4; l++)
                        if (((unsigned *)&r)[l] != ((unsigned *)&q)[l]) {
                            put(l);
                            put(((unsigned *)&r)[l]);
                            put(((unsigned *)&q)[l]);
                        }
                }
            }
        }
        if (count) {
            put(count);
            fail |= 1 << k;
        }
    }
    return fail || overlap_count != (32768 + 6) / 7;
}

/* One patch updates three stream offsets and emits eight immediate
 * attributes. Compare the full command range, stack scratch and registers.
 * The batch must decline a short ring before touching guest state. */
struct terrain_result {
    uint32_t regs[10], streams[12], packet[42], stack[8];
};
static int run_terrain(struct terrain_result *out, uint32_t patch, uint32_t put_va,
                       uint32_t index, unsigned capacity, int mode)
{
    const uint32_t owner = 0x500000, streams = 0x510000, dev = 0x24b0e0, sp = 0x6fff00;
    memset(&ctx, 0, sizeof ctx);
    g_esp = sp;
    g_esi = patch;
    g_edi = owner;
    g_eax = index;
    g_ebx = g_ecx = g_edx = 0x618f239u;
    g_ebp = 0xabcc1234;
    ST32(0x24b0d8, dev);
    ST32(dev, put_va);
    ST32(dev + 4, put_va + capacity);
    ST32(owner + 0x78bc, streams);
    memset(ram + streams, 0x34, sizeof out->streams);
    memset(ram + put_va - 4, 0x29, sizeof out->packet);
    memset(ram + sp - 32, 0x57, sizeof out->stack);
    uint32_t frame = 0x124b7ae;
    if (mode == 1)
        frame = ref_terrain();
    else if (mode == 2 && ssx3_TerrainAttributes(&frame) != (capacity >= 160))
        return 1;
    uint32_t regs[] = {frame, g_esp, g_esi, g_edi, g_eax, g_ebx, g_ecx, g_edx, g_ebp, MEM32(dev)};
    memcpy(out->regs, regs, sizeof regs);
    memcpy(out->streams, ram + streams, sizeof out->streams);
    memcpy(out->packet, ram + put_va - 4, sizeof out->packet);
    memcpy(out->stack, ram + sp - 32, sizeof out->stack);
    return 0;
}

static int test_terrain(void)
{
    for (unsigned j = 0; j < 4096; ++j) {
        uint32_t patch = 0x520000 + 4 * (j % 4), put_va = 0x530000 + 4 * ((j / 4) % 4);
        for (unsigned i = 0; i < 64; ++i) {
            rnd();
            ST32(patch + i * 4, seed);
        }
        struct terrain_result ref, fast;
        unsigned capacity = 4 * (j % 64);
        run_terrain(&ref, patch, put_va, seed, capacity, capacity >= 160);
        if (run_terrain(&fast, patch, put_va, seed, capacity, 2)) return 1;
        if (memcmp(&ref, &fast, sizeof ref)) return 2;
    }
    return 0;
}

/* Bone palettes, shader constants, terrain streams and attributes. */
static fn native_draw[] = {sub_001E8C40, sub_00232150, sub_00232FC0, sub_002317B0, sub_002320A0};
static fn lifted_draw[] = {ref_sub_001E8C40, ref_sub_00232150, ref_sub_00232FC0, ref_sub_002317B0,
                           ref_sub_002320A0};
struct outcome_draw {
    uint32_t regs[11];
    float xmm[8 * 4], args[6];
    uint32_t mm[16], cmd[64], dev[14], obj[16], m[128], cache[16], state[4];
};
static void run_draw(fn func, struct outcome_draw *record, unsigned k, unsigned j)
{
    memset(&ctx, 0, sizeof ctx);
    g_fp_control_word = 0x7f | ((j & 1) << 9) | ((j & 6) << 9);
    g_fp_top = (j >> 4) & 7;
    g_esp = 0x6fff00;
    unsigned a = 0x500000, b = 0x510000, d = 0x520000, w = 0x530000, p = 0x540000;
    memset(ram + d, 0, 512);
    memset(ram + p, 0, 256);
    memset(ram + g_esp, 0, 32);
    g_ecx = a;
    g_eax = g_edx = 0xabbaff33;
    g_ebp = g_seh_ebp = 0x622210;
    g_esi = d;
    g_edi = d + 4;
    unsigned slot = j % 180;
    if (k == 0) {
        ST32(a + 0x7f94, j % 64);
        ST32(a + 0x7f98 + 4 * ((j + 1) % 64), d);
        ST32(g_esp + 4, b);
        ST32(g_esp + 12, w);
        ST32(g_esp + 16, 8);
        ST32(g_esp + 20, j % 2 ? d : 0);
        for (int i = 0; i < 8; i++) {
            ST32(w + i * 12, (j + i) % 7);
            ST32(w + i * 12 + 4, w + 256 + i * 32);
        }
    } else if (k == 1 || k == 3 || k == 4) {
        memset(ram + 0x24a020 + slot * 16, 0xcd, 64);
        ST32(0x24b0d8, 0x24b0e0);
        ST32(g_esp + 4, (j % 17) - 1);
        memcpy(ram + g_esp + 8, ram + b + (j % 90) * 64, 16);
        g_ecx = slot;
        g_edx = b + (j % 90) * 64;
        ST32(0x24b0e0, p);
        ST32(0x24b0e4, p + 512);
    } else {
        unsigned n = j % 4 + 1, num = (j / 4) % 5;
        ST32(g_esp + 4, a);
#ifdef TEST_SDK
        // Only the SDK path handles null layouts without the guest fallback.
        if (j & 64) ST32(g_esp + 4, 0);
#endif
        ST32(g_esp + 8, n);
        ST32(g_esp + 12, w);
        ST32(0x24b0d8, 0x24b0e0);
        ST32(0x24ac38, j * 117);
        ST32(0x24b0e0, p);
        ST32(0x24b0e4, p + 512);
        ST32(0x24b0e0 + 44, 1000 + j);
        ST32(0x24b0e0 + 0xaf0, 0);
        ST32(0x24b0e0 + 0xaf4, num);
        memset(ram + 0x24b0e0 + 0xaf8, 0, 48);
        for (unsigned u = 0; u < 4; ++u) {
            ST32(0x24b0e0 + 0xaf8 + u * 12, (j & 128) ? b : b + 16 * ((u + 2) % 4));
            ST32(w + u * 12, b + 16 * u);
            ST32(w + u * 12 + 4, j % 24 + u);
            ST32(w + u * 12 + 8, j % 49 + u * 44);
            ST32(b + 16 * u, 0x80004);
            ST32(b + 16 * u + 4, j * 149 + u * 31);
            ST32(b + 16 * u + 8, 128);
        }
        for (int i = 0; i < 16; ++i) {
            ST32(a + 19 + i * 16, (j + i) % n);
            ST32(a + 23 + i * 16, j + i * 4);
            ST32(a + 27 + i * 16, j + i * 16);
        }
    }
#ifdef TEST_SDK
    if (func == native_draw[1]) run_sdk(0x232150);
    else if (func == native_draw[2]) run_sdk(0x232fc0);
    else if (func == native_draw[3]) run_sdk(0x2317b0);
    else if (func == native_draw[4]) run_sdk(0x2320a0);
    else
#endif
        func();
    uint32_t result[] = {g_esp, g_eax,     g_ecx,    g_edx,   g_esi,   g_edi,
                         g_ebp, g_seh_ebp, g_fp_top, g_fp_cc, g_fp_cmp};
    memcpy(record->regs, result, sizeof result);
    memcpy(record->xmm, &g_xmm0, 128);
    memcpy(record->mm, &g_mm0, 64);
    memcpy(record->cmd, ram + p, 256);
    memcpy(record->m, ram + d, 512);
    memcpy(record->cache, ram + 0x24a020 + slot * 16, 64);
    memcpy(record->dev, ram + 0x24b0e0 + 0xaf0, 56);
    memcpy(record->obj, ram + b, 64);
    memcpy(record->args, ram + 0x6fff04, 24);
    record->state[0] = MEM32(a + 0x7f94);
    record->state[1] = MEM32(0x24ac38);
    record->state[2] = MEM32(0x24b0e0);
}

static int test_draw(void)
{
    MEMF(0x28212c) = 1;
    MEMF(0x282df4) = 2;
    MEMF(0x2821c0) = 32767;
    for (int i = 0; i < 4096; i++)
        MEMF(0x510000 + i * 4) = rnd();
    int fail = 0;
    for (unsigned k = 0; k < 5; k++) {
        int count = 0;
        for (unsigned j = 0; j < 32768; j++) {
            for (int i = 0; i < 64; i++)
                MEMF(0x530100 + i * 4) = rnd();
            struct outcome_draw r = {0}, q = {0};
            run_draw(lifted_draw[k], &r, k, j);
            run_draw(native_draw[k], &q, k, j);
            if (memcmp(&r, &q, sizeof r)) {
                if (!count++) {
                    put(k);
                    put(j);
                    for (unsigned l = 0; l < sizeof r / 4; l++)
                        if (((unsigned *)&r)[l] != ((unsigned *)&q)[l]) {
                            put(l);
                            put(((unsigned *)&r)[l]);
                            put(((unsigned *)&q)[l]);
                        }
                }
            }
        }
        if (count) {
            put(count);
            fail |= 1 << k;
        }
    }
    return fail;
}

/* Compare the complete SDK stream update, including the saved frame, dirty
 * bits, register file and loop budget. Short rings and imminent yields must
 * fall back without disturbing the original loop. */
struct stream_result {
    uint32_t regs[8], stack[10], packet[52], device[10], dirty;
    xbox_guest_ts thread;
};

#ifdef TEST_MATERIAL
static void sdk_streams(void)
{
    extern int sdk_stream_update(uint32_t *, int *);
    uint32_t regs[] = {g_esp, g_eax, g_ecx, g_edx, g_ebx, g_esi, g_edi, g_seh_ebp};
    stream_hit = sdk_stream_update(regs, &g_loop_budget);
    g_esp = regs[0];
    g_eax = regs[1];
    g_ecx = regs[2];
    g_edx = regs[3];
}
#endif

static void run_streams(struct stream_result *out, unsigned j, fn func)
{
    const uint32_t dev = 0x24b0e0, layout = 0x510000, sp = 0x6fff00;
    uint32_t put_va = 0x540000 + 4*((j >> 2) & 7);
    uint32_t flags = ((j & 1) << 4) | ((j & 4) << 3) | ((j & 8) << 28) | ((j >> 6) & 0x40);
    uint32_t base = j & 2 ? j * 0x5ba931u : 0;
    unsigned mode = (j >> 5) & 7;
    memset(&ctx, 0x37, sizeof ctx);
    g_esp = sp;
    g_ebp = 0x6199c4;
    g_seh_ebp = 0x618ffc;
    g_eax = g_ebx = g_esi = 0xabc302;
    g_edi = g_edx = 0x937512;
    g_ecx = dev;
    g_fp_top = j & 7;
    g_df = j & 1;
    g_loop_budget = ((j & 1) ? 32 : 16) - (mode == 2);
    memset(ram + sp - 32, 0x23, sizeof out->stack);
    memset(ram + put_va - 4, 0x68, sizeof out->packet);
    ST32(sp + 4, base);
    ST32(0x24ac38, flags);
    ST32(dev, put_va);
    ST32(dev + 4, put_va + ((j & 1) ? 196 : 128) - 4*(mode == 1));
    ST32(dev + 32, base + 1);
    ST32(dev + 0x790, layout);
    ST32(layout + 4, j & 0x10);
    for (unsigned i = 0; i < 16; ++i) {
        uint32_t buf = 0x520000 + i*16;
        uint32_t a = layout + 0x14 + i*16;
        uint32_t v = (j * 179u + i) * 1664525u + 1013904223u;
        ST8(0x335920 + (j & 0x10) + i, (i + (j >> 8)) & 15);
        ST32(a, (v >> 19) & 15);
        ST32(a + 4, v);
        ST32(a + 8, mode == 4 ? 0x42 : mode == 5 || (v >> 21) % 3 ? 2 : 0x42);
        ST32(0x24d598 + i*12, 4 * (i + 1));
        ST32(0x24d59c + i*12, v >> 5);
        ST32(0x24d5a0 + i*12, mode == 4 || (v >> 16) % 5 ? buf : 0);
        ST32(buf + 4, v ^ 0x01234567u);
    }
    if (mode == 3) {
        /* Detect an alias on the last attribute after staging earlier ones. */
        uint32_t last = layout + 0x14 + 16 * ((15 + (j >> 8)) & 15);
        ST32(last, 0);
        ST32(last + 8, 0x42);
        ST32(0x24d5a0, put_va | (j & 0x100 ? 0x80000000u : 0));
    }
    func();
    uint32_t regs[] = {g_esp, g_eax, g_ecx, g_edx, g_ebx, g_esi, g_edi, g_fp_top};
    memcpy(out->regs, regs, sizeof regs);
    memcpy(out->stack, ram + sp - 32, sizeof out->stack);
    memcpy(out->packet, ram + put_va - 4, sizeof out->packet);
    memcpy(out->device, ram + dev, sizeof out->device);
    out->dirty = MEM32(0x24ac38);
    out->thread = ctx;
}

static int test_streams(void)
{
    uintptr_t saved_page = g_xbox_pagemap[0x805];
    g_xbox_pagemap[0x805] = (uintptr_t)ram - 0x80000000u;
    for (unsigned j = 0; j < 8192; ++j) {
        struct stream_result ref = {0}, fast = {0};
        run_streams(&ref, j, ref_streams);
        stream_hit = -1;
        run_streams(&fast, j, sub_002381C0);
        unsigned mode = (j >> 5) & 7;
        int expected = mode == 0 || mode >= 4;
        if (stream_hit != expected || memcmp(&ref, &fast, sizeof ref)) {
            put(j);
            return 1;
        }
#ifdef TEST_MATERIAL
        run_streams(&fast, j, sdk_streams);
        if (stream_hit != expected || memcmp(&ref, &fast, sizeof ref)) {
            put(j);
            return 2;
        }
#endif
    }
    g_xbox_pagemap[0x805] = saved_page;
    return 0;
}

/* Check every supported index count at all eight word offsets. */
static uint8_t sample[16800];
static int test_indices(void)
{
    for (unsigned i = 0; i < 8192; i++) {
        seed = seed * 1664525u + 1013904223u;
        ST32(0x410000 + 4 * i, seed);
    }
    uint32_t dev = 0x24b0e0;
    /* Both declaration orders, unused attributes and an unbound stream. */
    ST32(dev + 0x790, 0x530000);
    for (unsigned i = 0; i < 16; ++i) {
        ram[0x335920 + i] = i;
        ram[0x335930 + i] = 15 - i;
        ST32(0x530014 + 16*i, i % 4);
        ST32(0x530018 + 16*i, 9*i);
        ST32(0x53001c + 16*i, i % 5 ? 0x42 : 2);
        ST32(0x24d598 + 12*i, 8 + 4*i);
        ST32(0x24d59c + 12*i, 29*i);
        ST32(0x24d5a0 + 12*i, i == 2 ? 0 : 0x540000 + 16*i);
        ST32(0x540004 + 16*i, 0x81000000 + 64*i);
    }
#ifdef TEST_MATERIAL
    const unsigned modes = 3; // reference, clean packet, after state flush
#else
    const unsigned modes = 2;
#endif
    for (unsigned n = 0; n <= 8192; n++)
        for (unsigned pad = 0; pad < 8; pad++) {
            unsigned len = n * 2 + 352;
            uint32_t put0 = 0x500000 + pad * 4;
            uint32_t reg[32] = {0};
            for (unsigned mode = 0; mode < modes; mode++) {
                memset(&ctx, 0, sizeof ctx);
                g_esp = 0x610000;
                g_ebp = g_seh_ebp = 0x620000;
                g_esi = 11;
                g_edi = 12;
                g_ebx = 14;
                memset(ram + put0, 0x33, len);
                ST32(0x24b0d8, dev);
                ST32(0x530004, n & 16);
                ST32(0x24ac38, (n & 1) ? 0x40000070 : (n & 2) ? 0x70 : 0x20);
                ST32(dev, put0);
                ST32(dev + 4, put0 + 0x20000);
                ST32(dev + 8, 55);
                ST32(dev + 28, (n & 4) ? 44 : (n & 8) ? 0 : 111);
                ST32(dev + 32, 44);
                ST32(g_esp + 4, 6);
                ST32(g_esp + 8, n);
                ST32(g_esp + 12, 0x410000);
                if (!mode)
                    ref_sub_00231470();
                else
#ifdef TEST_SDK
                    run_sdk(mode == 1 ? 0x231470 : 0x23148d);
#else
                    sub_00231470();
#endif
                uint32_t r[32] = {g_eax,           g_edx,           g_ecx,          g_esp,
                                  g_ebp,           g_seh_ebp,       g_ebx,          g_esi,
                                  g_edi,           MEM32(dev),      MEM32(dev + 8), MEM32(0x24ac38),
                                  MEM32(0x610004), MEM32(0x610008), MEM32(0x61000c), MEM32(dev + 32)};
                memcpy(r + 16, &g_mm0, 64);
                if (!mode) {
                    memcpy(reg, r, sizeof r);
                    memcpy(sample, ram + put0, len);
                } else if (memcmp(reg, r, sizeof r) || memcmp(sample, ram + put0, len)) {
                    put(n);
                    put(pad);
                    for (unsigned j = 0; j < 32; j++)
                        if (reg[j] != r[j]) {
                            put(j);
                            put(reg[j]);
                            put(r[j]);
                        }
                    return 1;
                }
            }
        }
    return 0;
}

/* Compare both vertex layouts to the per-vertex decoder. */
static uint8_t input[4096] __attribute__((aligned(16)));
static uint16_t indices[256];
static float a[256][64], b[257][64];
static int test_fetch(void)
{
    unsigned seed = 0x143245;
    s_fp_n = 16;
    for (unsigned j = 0; j < 1000; j++) {
        for (unsigned i = 0; i < sizeof input; i++) {
            seed = 1664525u * seed + 1013904223u;
            input[i] = seed >> 24;
        }
        for (unsigned i = 0; i < 256; i++)
            indices[i] = input[i];
        for (unsigned i = 0; i < 16; i++) {
            FetchOp *o = s_fp + i;
            o->n = (i % 4) + 1;
            o->kind = (i / 4 + j) % 8;
            o->slot = (i * 3 + j) % 16;
            o->stride = j % 15 + 1;
            o->limit = (size_t)-1;
            o->base = input + 16 * i % 97;
            memcpy(o->imm, input + i, 16);
        }
        memset(a, 0, sizeof a);
        memset(b, 0x55, sizeof b);
        for (unsigned i = 0; i < 256; i++)
            fetch_inputs_plan(indices[i], a[i]);
        fetch_rows_plan(indices, 256, &b[0][0], 64, NULL, NULL);
        if (memcmp(a, b, sizeof a))
            return 1;
        uint32_t cols[16], size = 0;
        memset(b, 0x55, sizeof b);
        fetch_rows_plan(indices, 256, &b[0][0], 64, cols, &size);
        if (memcmp(a[0], b[0], sizeof a[0]))
            return 2;
        for (unsigned row = 0; row < 256; row++)
            for (unsigned slot = 0; slot < 16; slot++) {
                unsigned off = (cols[slot] >> 1) + (cols[slot] & 1) * row;
                if (off >= size)
                    return 3;
                if (memcmp(&a[row][4 * slot], (float *)b + 64 + 4 * off, 16))
                    return 4;
            }
    }
    return 0;
}

static int test_batch(void)
{
    static VkrContext gpu;
    gpu.batching = gpu.batch_raw = true;
    uint16_t indices[] = {0, 1, 2, 3};
    VkrDrawState s = {.topology = VKR_TOPO_STRIP, .indices16 = indices};
    float vertices[16] = {1};
    draw_rows(&gpu, vertices, 4, 1, NULL, 4, &s);
    vertices[0] = 2;
    draw_rows(&gpu, vertices, 4, 1, NULL, 4, &s);
    if (submissions || gpu.merged_frame != 1 || ((float *)gpu.batch.data)[0] != 1 ||
        ((float *)gpu.batch.data)[16] != 2) return 1;
    s.stencil_ref++;
    draw_rows(&gpu, vertices, 4, 1, NULL, 4, &s);
    uint16_t expected[] = {0,1,2,3,UINT16_MAX,4,5,6,7};
    if (submissions != 1 || restart || last_count != 9 || memcmp(expected, submitted, sizeof expected))
        return 2;
    flush_batch(&gpu);
    uint32_t pixel = 0;
    VkrRawRange range = {&pixel, 4};
    VkrRawInput input = {.kind = 2, .stride = 4};
    s.raw = &input;
    s.raw_nin = s.raw_nranges = 1;
    s.raw_ranges = &range;
    indices[3] = 1023;
    for (unsigned j = 0; j < 63; ++j) {
        pixel = 42 + j;
        if (!draw_rows(&gpu, NULL, 0, 1, NULL, 4, &s)) return 3;
    }
    for (unsigned j = 0; j < 63; ++j) {
        unsigned index = gpu.batch.indices[5*j + 3];
        unsigned offset = ((uint32_t *)gpu.batch.data)[(index >> 10) * 8];
        if ((index & 1023) != 1023 || index == UINT16_MAX || offset >= sizeof gpu.cpu ||
            *(uint32_t *)(gpu.cpu + offset) != 42 + j) return 4;
    }
    draw_rows(&gpu, NULL, 0, 1, NULL, 4, &s);
    if (submissions != 3 || last_count != 314 || last_slots != 1) return 5;
    indices[3] = 1024;
    draw_rows(&gpu, NULL, 0, 1, NULL, 4, &s);
    if (submissions != 5 || last_slots || submitted[3] != 1024 || gpu.batch.count) return 6;
    uint16_t packed[17] = {0};
    for (unsigned i = 0; i < 17; i++) {
        packed[i] = 1024;
        if (small_rows(packed, 17)) return 7;
        packed[i] = 1023;
    }
    if (!small_rows(packed, 17)) return 8;
    /* The fixed vertex path supplies 32-bit triangle indices. */
    VkrVertex quad[4] = {0};
    VkrDrawState fixed = {.topology = VKR_TOPO_TRIANGLES};
    uint32_t triangles[] = {0, 1, 2, 2, 1, 3};
    for (unsigned i = 0; i < 2; ++i)
        draw_rows(&gpu, quad, 4, 0, triangles, 6, &fixed);
    flush_batch(&gpu);
    if (submissions != 6 || last_count != 12 || last_slots || restart) return 9;
    for (unsigned i = 0; i < 12; i++)
        if (submitted[i] != triangles[i % 6] + 4*(i / 6)) return 10;
    gpu.batching = false;
    draw_rows(&gpu, NULL, 0, 1, NULL, 17, &(VkrDrawState){
        .topology = VKR_TOPO_STRIP, .indices16 = packed, .raw = &input, .raw_nin = 1});
    if (submissions != 7 || gpu.batch.count || last_slots || last_count != 17) return 11;
    return 0;
}

/* Include the bytes around each upload in the comparison. */
static uint8_t from[8448], dst[8448], ref[8448];
static int test_stream(void)
{
    for (unsigned j = 0; j < 8448; j++)
        from[j] = (j * 7u + 11u) ^ 0xa5;
    for (unsigned bytes = 0; bytes <= 8192; bytes++) {
        for (unsigned align = 0; align < 16; align++) {
            unsigned src = 31 - align;
            memset(dst, 0xcc, sizeof dst);
            memset(ref, 0xcc, sizeof ref);
            memcpy(ref + align, from + src, bytes);
            stream_upload(dst + align, from + src, bytes);
            if (memcmp(dst, ref, sizeof ref))
                return 1;
        }
    }
    return 0;
}

/* x87 rounding, unaligned moves and MMIO fallback. */
static int test_memory(void)
{
    for (unsigned i = 0; i < 4096; i++)
        g_xbox_pagemap[i] = (uintptr_t)ram - ((i & ~7) << 20);
    unsigned long long seed = 332;
    for (int i = 0; i < 2000000; i++) {
        seed = seed * 6364136223846793005ul + 1442695040888963407ul;
        union {
            uint64_t u;
            double v;
        } x = {.u = seed}, a, b;
        a.v = recomp_fp_round24(x.v);
        b.v = ssx3_round24(x.v);
        if (a.u != b.u)
            return 1;
        uint32_t addr = (seed >> 32) & 0x803fffffu;
        RecompXmm f = {.q = {seed, ~seed}};
        XMM_STORE(addr, f);
        RecompXmm q = XMM_MEM(addr);
        if (q.q[0] != seed || q.q[1] != ~seed)
            return 2;
    }
    RecompXmm v = XMM_MEM(0xfe800000);
    XMM_STORE(0xfe800000, v);
    if (r != 4)
        return r + 10;
    if (w != 4)
        return w + 20;
    return (v.u[3] != 0xfe80000c) ? 30 : 0;
}

static int test_draw_chain(void)
{
    const uint32_t ren = 0x300000, entry = 0x400000, obj = 0x500000, vt = 0x281c40;
    uint32_t bad = 0, table = 0;
    ST32(ren + 0x81b0, entry);
    ST32(entry, obj);
    ST16(entry + 32, 1);
    ST32(entry + 36, obj + 4);
    ST16(entry + 68, 0xffff);
    ST32(obj, vt);
    ST32(obj + 4, vt);
    ST32(vt, 0x11000);
    if (!drawq_entry_ok(ren, entry, &bad, &table))
        return 1;
    ST32(obj + 4, 0xc3b4f988);
    if (drawq_entry_ok(ren, entry, &bad, &table) || bad != obj + 4 || table != 0xc3b4f988)
        return 2;
    ST32(obj + 4, vt);
    ST16(entry + 68, 0); /* A cycle must terminate at the chain limit. */
    return drawq_entry_ok(ren, entry, &bad, &table) ? 3 : 0;
}

static int test_list_limits(void)
{
    const uint32_t renderer = 0x300000, visitor = 0x310000;
    const uint32_t cases[][3] = {
        {0xd1ea0, 0x205c, 2048}, {0xd1ea0, 0x4060, 1024}, {0xd1ff0, 0x205c, 2048},
        {0xd2490, 0x205c, 2048}, {0xd2060, 0x706c, 512},  {0xd2230, 0x7a7c, 64},
        {0xd3540, 0x54, 512},    {0xd3540, 0x1058, 512}
    };
    ST32(visitor, renderer);
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        uint32_t pc = cases[i][0], count = renderer + cases[i][1], cap = cases[i][2];
        uint32_t self = pc == 0xd3540 ? visitor : renderer;
        ST32(count, cap - 1);
        if (ssx_list_full(pc, self)) return 1 + 2*i;
        ST32(count, cap);
        if (!ssx_list_full(pc, self)) return 2 + 2*i;
        ST32(count, 0);
    }
    return 0;
}

/* One opaque terrain patch. Compare the strip's MMX tail with the
 * ordinary index writer at every alignment, including odd counts. */
static int test_patch(void)
{
    const unsigned d = 0x24b0e0, patch = 0x410000, owner = 0x420000, sp = 0x440000;
    const unsigned streams = 0x450000, layout = 0x460000, item = 0x470000, ix = 0x480000;
    const unsigned tex = 0x490000, vb = 0x491000, ring = 0x500000;
    uint8_t mm[64], ref[64];
    memset(ram+d, 0, 0x1000);
    memset(ram+patch, 0, ring-patch);
    ST32(0x24b0d8, d);
    ST32(0x24ac38, 0);
    ST32(d+4, ring+0x10000);
    ST32(d+0x780, 1);
    ST32(d+0x788, 1);
    ST32(d+0x78c, 33);
    ST32(d+0xf78, tex);
    ST32(tex, 0x80001);
    ST32(tex+12, 0x30);
    ST32(owner+0x16f4, tex+64);
    ST32(tex+80, tex);
    ST32(owner+0x78bc, streams);
    ST32(patch+0x60, 0x3f800000);
    ST32(patch+0x64, item+32);
    ST32(item+64, item+80);
    ST32(item+80, item);
    ST32(item+4, ix);
    ST32(patch+0x68, item+8);
    ST32(item+8, item+12);
    ST32(item+12, 0xffff0000);
    ST32(patch+0x100, layout);
    for (unsigned i = 0; i < 4; ++i) ST32(streams+i*12, vb);
    for (unsigned i = 0; i < 2000; ++i) ram[ix+4+i] = i*13 + (i>>8);
    ST32(d, ring);
    ST32(ix, 5 << 16);
    ST32(vb, 1);
    ST32(layout+19, 4);
    if (ssx_patch_draw(patch, owner, sp, 4, mm) || MEM32(streams+20) || MEM32(d) != ring)
        return 1;
    ST32(layout+19, 0);
    ST32(tex, 0x80000);
    if (ssx_patch_draw(patch, owner, sp, 4, mm) || MEM32(tex) != 0x80000) return 2;
    ST32(tex, 0x80001);
    for (unsigned n = 1; n <= SSX_PATCH_MAX; ++n) {
        for (unsigned pad = 0; pad < 8; ++pad) {
            unsigned put = ring + 4*pad, a, c, e;
            memset(mm, 0xaa, sizeof mm);
            memset(ref, 0xaa, sizeof ref);
            ST32(d, put);
            ST32(ix, n << 16);
            if (!ssx_patch_draw(patch, owner, sp, 4, mm)) return 3;
            SsxPatch *p = (SsxPatch *)(ram+put+4);
            unsigned words = sizeof(*p)/4 + (n+1)/2;
            if (MEM32(d) != put + 4*(words+1) || p->program != 2 ||
                p->tag_count != (SSX_PATCH_TAG | n) || memcmp(p->indices, ram+ix+4, 2*n) ||
                MEM32(tex) != 0x80001 || MEM32(vb) != 0x200001) return 4;
            ST32(d, put + 88*4);
            ST32(sp+4, 6);
            ST32(sp+8, n);
            ST32(sp+12, ix+4);
            if (!ssx_index_packet(sp, &a, &c, &e, ref) || memcmp(mm, ref, 64)) return 5;
        }
    }
    return 0;
}

static void check(int result, unsigned group)
{
    if (!result)
        return;
    put(group);
    put(result);
    __asm__ volatile("mov w0, %w0; mov x8, #93; svc #0" ::"r"(group) : "x0", "x8", "memory");
}
#if SSX_WINDOW
static long sys(long n, long a, long b, long c, long d, long e, long f)
{
    register long x8 __asm__("x8") = n, x0 __asm__("x0") = a, x1 __asm__("x1") = b, x2 __asm__("x2") = c,
                  x3 __asm__("x3") = d, x4 __asm__("x4") = e, x5 __asm__("x5") = f;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5) : "memory");
    return x0;
}
/* As on the console: guest 0x80000000 sits 2 GB above guest 0. Both views
 * share pages here, since the fixtures expect the two ranges to alias. */
static int map_window(void)
{
    long fd = sys(279 /* memfd_create */, (long)"ram", 0, 0, 0, 0, 0);
    if (fd < 0 || sys(46 /* ftruncate */, fd, sizeof ram, 0, 0, 0, 0))
        return 1;
    for (int i = 0; i < 2; i++) {
        long at = (long)ram + i * 0x80000000l;
        if (sys(222 /* mmap */, at, sizeof ram, 3, 0x11 /* shared, fixed */, fd, 0) != at)
            return 1;
    }
    return 0;
}
#endif
void _start(void)
{
    g_guest_tsr = &ctx;
#if SSX_WINDOW
    check(map_window(), 14);
#endif
    for (unsigned i = 0; i < 4096; i++)
        g_xbox_pagemap[i] = (uintptr_t)ram;
    check(test_list_limits(), 13);
    check(test_draw_chain(), 11);
    check(test_math(), 1);
    check(test_draw(), 2);
    check(test_indices(), 3);
    check(test_fetch(), 4);
    check(test_stream(), 5);
    check(test_memory(), 6);
    check(test_terrain(), 7);
    check(test_streams(), 15);
    check(test_batch(), 10);
    check(test_patch(), 14);
#ifdef TEST_SDK
    r = w = 0;
#ifdef TEST_MATERIAL
    extern int sdk_material(void);
    check(sdk_material(), 12);
#endif
    check(sdk_scalars(), 8);
    check(r != 5 || w != 5, 9);
#endif
    __asm__ volatile("mov w0, #0; mov x8, #93; svc #0" ::: "x0", "x8", "memory");
}
