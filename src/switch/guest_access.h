/* Included only for translated SSX 3 functions. The toolkit's page table
 * covers RAM, the contiguous heap, mirrors and the tiled aperture. A single
 * indexed load replaces two base loads and a region select on Cortex-A57.
 * Keep device reads, writes and ordering on the toolkit's slow path. */
#pragma once
#define RECOMP_GENERATED_CODE
#include "gen/recomp_types.h"

#if defined(XBOX_FAST_RAM) && defined(XBOX_PTR_MAPPED)
static inline __attribute__((always_inline)) uintptr_t ssx3_ptr(uint32_t a)
{
    return XBOX_PTR_MAPPED(a);
}
#undef XBOX_PTR
#define XBOX_PTR(a) ssx3_ptr((uint32_t)(a))

#define SSX3_ACCESS(bits, T)                                                      \
static inline __attribute__((always_inline)) T ssx3_ld##bits(uint32_t a) {        \
    if (__builtin_expect(a >= 0xFD000000u, 0)) return recomp_ld##bits##_slow(a);   \
    return *(volatile T *)XBOX_PTR_MAPPED(a);                                    \
}                                                                                 \
static inline __attribute__((always_inline)) void ssx3_st##bits(uint32_t a, T v) {\
    if (__builtin_expect(a >= 0xFD000000u, 0)) recomp_st##bits##_slow(a, v);       \
    else *(volatile T *)XBOX_PTR_MAPPED(a) = v;                                  \
}
SSX3_ACCESS(8, uint8_t)
SSX3_ACCESS(16, uint16_t)
SSX3_ACCESS(32, uint32_t)
#undef SSX3_ACCESS

#define recomp_ld8  ssx3_ld8
#define recomp_ld16 ssx3_ld16
#define recomp_ld32 ssx3_ld32
#define recomp_st8  ssx3_st8
#define recomp_st16 ssx3_st16
#define recomp_st32 ssx3_st32

/* A whole movups fits in one unaligned AArch64 vector access in
 * either contiguous 64 MiB region. Keep the four individual lane accesses
 * for devices and mappings that can change within a vector. */
typedef struct __attribute__((packed, may_alias)) { RecompXmm value; } SsxXmm;
static inline __attribute__((always_inline)) RecompXmm ssx3_xmm_load(uint32_t a)
{
    if (__builtin_expect((a & 0x7fffffffu) <= 0x03fffff0u, 1))
        return ((const volatile SsxXmm *)XBOX_PTR_MAPPED(a))->value;
    return XMM_MEM(a);
}
static inline __attribute__((always_inline)) void ssx3_xmm_store(uint32_t a, RecompXmm x)
{
    if (__builtin_expect((a & 0x7fffffffu) <= 0x03fffff0u, 1))
        ((volatile SsxXmm *)XBOX_PTR_MAPPED(a))->value = x;
    else XMM_STORE(a, x);
}
#define XMM_MEM   ssx3_xmm_load
#define XMM_STORE ssx3_xmm_store

/* x87 PC=24 keeps a wide exponent. Test the magnitude as binary64 bits
 * so the common zero and normal-float cases need no libm calls. Keep the
 * unusual exponents out of the translated functions' stack frames. */
static __attribute__((cold, noinline, unused)) double ssx3_round_wide(double x)
{
    return recomp_fp_round24(x);
}
static inline __attribute__((always_inline)) double ssx3_round24(double x)
{
    uint64_t mag;
    memcpy(&mag, &x, sizeof mag);
    mag &= UINT64_C(0x7fffffffffffffff);
    const uint64_t lo = UINT64_C(0x3810000000000000); /* FLT_MIN */
    const uint64_t hi = UINT64_C(0x47efffffe0000000); /* FLT_MAX */
    if (__builtin_expect(mag - lo <= hi - lo || !mag, 1))
        return (double)(float)x;
    return ssx3_round_wide(x);
}
#undef RECOMP_FP_PC
#define RECOMP_FP_PC(x) ((g_fp_control_word & 0x300u) ? (double)(x) : ssx3_round24(x))

/* The game's stacks are in the low 64 MiB. Check the actual address so
 * a moved stack still works. Preserve x86 operand evaluation order. */
#undef PUSH32
#define PUSH32(sp, val) do {                                           \
    uint32_t _pv = (uint32_t)(val);                                    \
    (sp) -= 4;                                                         \
    if (__builtin_expect((uint32_t)(sp) < 0x04000000u, 1))             \
        *(volatile uint32_t *)(g_xbox_ram_host + (uint32_t)(sp)) = _pv;\
    else recomp_st32_slow((sp), _pv);                                  \
} while (0)
#undef POP32
#define POP32(sp, dst) do {                                            \
    (dst) = __builtin_expect((uint32_t)(sp) < 0x04000000u, 1)          \
        ? *(volatile uint32_t *)(g_xbox_ram_host + (uint32_t)(sp))     \
        : recomp_ld32_slow(sp);                                        \
    (sp) += 4;                                                         \
} while (0)
#endif
