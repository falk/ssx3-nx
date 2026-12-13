#pragma once
#include "cpu/x86_ops.h"

// SSX3NX maps low RAM, the contiguous heap and the GPU apertures separately.
// The Switch cannot reserve a 4 GiB linear window for guest addresses.
extern "C" {
extern uintptr_t g_xbox_pagemap[4096];
uint32_t xbox_mmio_read(uint32_t, int);
void xbox_mmio_write(uint32_t, uint32_t, int);
}

static inline uint8_t* ssx_ptr(uint32_t a) {
    return reinterpret_cast<uint8_t*>(g_xbox_pagemap[a >> 20] + a);
}

// Polling loops share RAM with the GPU and interrupt threads. Preserve each
// guest access, including unaligned x86 words.
template<class T> struct __attribute__((packed, may_alias)) SsxWord { T value; };

template<class T> struct SsxMemory {
    uint32_t a;
    operator T() const {
        T v;
        if (__builtin_expect(a >= 0xfd000000u && a < 0xff000000u, 0)) {
            if constexpr (sizeof(T) > 4) {
                uint32_t parts[] = {SsxMemory<uint32_t>{a}, SsxMemory<uint32_t>{a+4}};
                __builtin_memcpy(&v, parts, sizeof v);
            } else {
                using U = std::conditional_t<sizeof(T)==1,uint8_t,std::conditional_t<sizeof(T)==2,uint16_t,uint32_t>>;
                U bits = a >= 0xfe800000u ? xbox_mmio_read(a, sizeof(T)) :
                    __atomic_load_n(reinterpret_cast<U*>(ssx_ptr(a)), __ATOMIC_ACQUIRE);
                __builtin_memcpy(&v, &bits, sizeof v);
            }
        } else v = reinterpret_cast<volatile SsxWord<T>*>(ssx_ptr(a))->value;
        return v;
    }
    void operator=(T v) const {
        if (__builtin_expect(a >= 0xfd000000u && a < 0xff000000u, 0)) {
            if constexpr (sizeof(T) > 4) {
                uint32_t parts[2];
                __builtin_memcpy(parts, &v, sizeof v);
                SsxMemory<uint32_t>{a} = parts[0];
                SsxMemory<uint32_t>{a+4} = parts[1];
            } else {
                using U = std::conditional_t<sizeof(T)==1,uint8_t,std::conditional_t<sizeof(T)==2,uint16_t,uint32_t>>;
                U bits;
                __builtin_memcpy(&bits, &v, sizeof v);
                if (a >= 0xfe800000u) xbox_mmio_write(a, bits, sizeof(T));
                else __atomic_store_n(reinterpret_cast<U*>(ssx_ptr(a)), bits, __ATOMIC_RELEASE);
            }
        } else reinterpret_cast<volatile SsxWord<T>*>(ssx_ptr(a))->value = v;
    }
    void operator=(const SsxMemory& rhs) const { *this = T(rhs); }
};

#undef X86_MEM8
#undef X86_MEM16
#undef X86_MEM32
#undef X86_MEM64
#undef X86_MEMF32
#undef X86_MEMF64
#undef X86_PTR
#undef X86_LD128
#undef X86_ST128
#define X86_MEM8(a) SsxMemory<uint8_t>{uint32_t(a)}
#define X86_MEM16(a) SsxMemory<uint16_t>{uint32_t(a)}
#define X86_MEM32(a) SsxMemory<uint32_t>{uint32_t(a)}
#define X86_MEM64(a) SsxMemory<uint64_t>{uint32_t(a)}
#define X86_MEMF32(a) SsxMemory<float>{uint32_t(a)}
#define X86_MEMF64(a) SsxMemory<double>{uint32_t(a)}
#define X86_PTR(T,a) reinterpret_cast<T*>(ssx_ptr(uint32_t(a)))
#define X86_LD128(a) x86_ld128(ssx_ptr(uint32_t(a)))
#define X86_ST128(a,v) x86_st128(ssx_ptr(uint32_t(a)),(v))

// Repeated string instructions can wrap, overlap or cross a mapping boundary.
template<bool copy> inline void ssx_rep(X86Context& c, uint32_t w) {
    const uint32_t step = c.df ? -w : w;
    while (c.ecx) {
        uint32_t v = c.eax;
        if (copy) {
            v = w == 4 ? uint32_t(X86_MEM32(c.esi)) : w == 2 ? uint16_t(X86_MEM16(c.esi)) : uint8_t(X86_MEM8(c.esi));
            c.esi += step;
        }
        if (w == 4) X86_MEM32(c.edi) = v;
        else if (w == 2) X86_MEM16(c.edi) = v;
        else X86_MEM8(c.edi) = v;
        c.edi += step;
        --c.ecx;
    }
}
#define x86_rep_movs(ctx,base,w) ssx_rep<true>(ctx,w)
#define x86_rep_stos(ctx,base,w) ssx_rep<false>(ctx,w)

// A spinning guest must let the I/O worker and interrupt callbacks run.
// Use the platform thread's budget through ctx.host (Clang and devkitA64
// use different TLS access conventions).
extern "C" void recomp_loop_yield();
static inline void ssx_loop(X86Context& c) {
    if (--*static_cast<int*>(c.host) < 0) recomp_loop_yield();
}
