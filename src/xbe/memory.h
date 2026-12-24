#pragma once
#include "cpu/x86_ops.h"

// SSX3NX maps low RAM, the contiguous heap and the GPU apertures separately.
// With SSX_WINDOW, RAM and the contiguous heap also sit at their guest offsets
// from one host base (src/switch/guest_window.c). The page map covers the rest.
#ifndef SSX_WINDOW
#define SSX_WINDOW 0
#endif
extern "C" {
extern uintptr_t g_xbox_pagemap[4096] __attribute__((visibility("hidden")));
uint32_t xbox_mmio_read(uint32_t, int);
void xbox_mmio_write(uint32_t, uint32_t, int);
}

static inline uint8_t* ssx_ptr(uint32_t a) {
    return reinterpret_cast<uint8_t*>(g_xbox_pagemap[a >> 20] + a);
}

// Preserve unaligned x86 accesses and cross-type aliasing. Loop headers emit
// a compiler memory barrier via ssx_loop() so polling loops still observe
// updates from the GPU and interrupt threads without blocking register
// promotion or load/store pairing in straight-line code.
template<class T> struct __attribute__((packed, may_alias)) SsxWord { T value; };

template<class T> struct SsxMemory {
    uint32_t a;
    operator T() const {
        if (__builtin_expect(a >= 0xfd000000u && a < 0xff000000u, 0))
            return device_load(a);
        return reinterpret_cast<SsxWord<T>*>(ssx_ptr(a))->value;
    }
    void operator=(T v) const {
        if (__builtin_expect(a >= 0xfd000000u && a < 0xff000000u, 0))
            return device_store(a, v);
        reinterpret_cast<SsxWord<T>*>(ssx_ptr(a))->value = v;
    }
    // Keep device ordering and split accesses out of hot translated blocks.
    static __attribute__((cold, noinline)) T device_load(uint32_t a) {
        T v;
        if constexpr (sizeof(T) > 4) {
            uint32_t parts[] = {SsxMemory<uint32_t>{a}, SsxMemory<uint32_t>{a+4}};
            __builtin_memcpy(&v, parts, sizeof v);
        } else {
            using U = std::conditional_t<sizeof(T)==1,uint8_t,std::conditional_t<sizeof(T)==2,uint16_t,uint32_t>>;
            U bits = a >= 0xfe800000u ? xbox_mmio_read(a, sizeof(T)) :
                __atomic_load_n(reinterpret_cast<U*>(ssx_ptr(a)), __ATOMIC_ACQUIRE);
            __builtin_memcpy(&v, &bits, sizeof v);
        }
        return v;
    }
    static __attribute__((cold, noinline)) void device_store(uint32_t a, T v) {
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
    }
    void operator=(const SsxMemory& rhs) const { *this = T(rhs); }
};

#if SSX_WINDOW
// Clear bits 26-30 mean 00000000-03FFFFFF or 80000000-83FFFFFF, the two ranges
// the window maps. An access that straddles the end lands in its tail pages.
static inline bool ssx_linear(uint32_t a) {
    return __builtin_expect(!(a & 0x7c000000u), 1);
}

template<class T> struct SsxRam {
    uint8_t* ram;
    uint32_t a;
    operator T() const {
        if (ssx_linear(a))
            return reinterpret_cast<SsxWord<T>*>(ram + a)->value;
        return load(a);
    }
    void operator=(T v) const {
        if (ssx_linear(a))
            reinterpret_cast<SsxWord<T>*>(ram + a)->value = v;
        else
            store(a, v);
    }
    void operator=(const SsxRam& rhs) const { *this = T(rhs); }
    static __attribute__((cold, noinline)) T load(uint32_t a) { return SsxMemory<T>{a}; }
    static __attribute__((cold, noinline)) void store(uint32_t a, T v) { SsxMemory<T>{a} = v; }
};

static inline uint8_t* ssx_vec(uint8_t* ram, uint32_t a) {
    return ssx_linear(a) ? ram + a : ssx_ptr(a);
}
#else
// guest_wasm verifies that the first 64 MiB are linear at startup. Mapped
// and device addresses still use SsxMemory, including its barriers and MMIO
// side effects.
template<class T> struct SsxRam {
    uint8_t* ram;
    uint32_t a;
    operator T() const {
        if (__builtin_expect(a <= 0x04000000u - sizeof(T), 1))
            return reinterpret_cast<SsxWord<T>*>(ram + a)->value;
        return SsxMemory<T>{a};
    }
    void operator=(T v) const {
        if (__builtin_expect(a <= 0x04000000u - sizeof(T), 1))
            reinterpret_cast<SsxWord<T>*>(ram + a)->value = v;
        else
            SsxMemory<T>{a} = v;
    }
    void operator=(const SsxRam& rhs) const { *this = T(rhs); }
};
#endif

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
    asm volatile("" ::: "memory");
    if (--*static_cast<int*>(c.host) < 0) recomp_loop_yield();
}

// The platform allocates guest stacks in the first 64 MiB. Keep the
// checked mapping for any stack switch, including the last partial word.
static inline uint32_t ssx_stack_load(uint8_t* ram, uint32_t sp) {
    return SsxRam<uint32_t>{ram, sp};
}

static inline void ssx_stack_store(uint8_t* ram, uint32_t sp, uint32_t value) {
    SsxRam<uint32_t>{ram, sp} = value;
}

static inline void ssx_push(uint8_t* ram, uint32_t& sp, uint32_t value) {
    sp -= 4;
    ssx_stack_store(ram, sp, value);
}

#undef X86_PUSHL
#undef X86_PUSH32
#define X86_PUSHL(v) ssx_push(base, x86_esp, (v))
#define X86_PUSH32(v) ssx_push(base, ctx.esp, (v))

// The caller has already pushed the return address. Defer ring wraps,
// device writes and pending scheduler yields to the original routine.
static inline bool ssx_method(X86Context& c, uint8_t* ram, uint32_t& result,
                              uint32_t method, uint32_t value, uint32_t& sp) {
    auto budget = static_cast<int*>(c.host);
    if (*budget <= 0)
        return false;
    const uint32_t put = ssx_stack_load(ram, 0x24b0e0);
    if ((put & 0x7fffffffu) > 0x03fffff8 || put + 8 >= ssx_stack_load(ram, 0x24b0e4))
        return false;
    --*budget;
    result = put + 8;
    ssx_stack_store(ram, 0x24b0e0, result);
    auto cmd = reinterpret_cast<SsxWord<uint32_t>*>(ssx_ptr(put));
    cmd[0].value = method;
    cmd[1].value = value;
    sp += 4;
    return true;
}
