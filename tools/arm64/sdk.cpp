// Feed the same fixtures as check.c through the SDK register ABI.
#include <initializer_list>
#include "xbe/leaf.h"
#ifdef TEST_MATERIAL
X86_EXTERN_FUNC(xbe_sub_00231470);
#endif

extern "C" void sdk_draw_math(unsigned pc, uint32_t* regs, void* mm, void* xmm, double* st) {
    native_leaves = true;
    X86Context c{};
    int budget = 4;
    c.host = &budget;
    c.esp = regs[0];
    c.eax = regs[1];
    c.ecx = regs[2];
    c.edx = regs[3];
    c.fcw = regs[4];
    c.top = regs[5];
    memcpy(c.st, st, sizeof c.st);
    memcpy(c.xmm, xmm, sizeof c.xmm);
    c.ebp = 0xa5a5a5a5;
    memcpy(c.mm, mm, sizeof c.mm);
    bool ok = false;
    switch (pc) {
    case 0x1d720: ok = ssx_leaf<0x1d720>(c); break;
    case 0x1d9d0: ok = ssx_leaf<0x1d9d0>(c); break;
    case 0x1e4b0: ok = ssx_leaf<0x1e4b0>(c); break;
    case 0x5a5b0: ok = ssx_leaf<0x5a5b0>(c); break;

    case 0x2317b0: ok = ssx_leaf<0x2317b0>(c); break;
    case 0x232fc0:
        ok = ssx_leaf<0x232fc0>(c);
        if (!uint32_t(X86_MEM32(regs[0] + 4)) && budget != 4 - int(c.eax))
            __builtin_trap();
        break;
    case 0x231470: ok = ssx_leaf<0x231470>(c); break;
#ifdef TEST_MATERIAL
    case 0x23148d: {
        int budget = 100000;
        c.host = &budget;
        X86_MEM32(0x24ac38) = uint32_t(X86_MEM32(0x24ac38)) | 0x4800;
        xbe_sub_00231470(c, ssx_ptr(0));
        ok = true;
        break;
    }
#endif
    case 0x149a80: {
        // The generated caller holds the authoritative registers locally.
        uint32_t eax = c.eax, esp = c.esp, edx = c.edx;
        c.esp = c.eax = c.ecx = c.edx = 0;
        ok = ssx_direct<0x149a80>(c, eax, regs[2], edx, esp);
        if (c.esp || c.eax || c.ecx || c.edx)
            __builtin_trap();
        c.eax = eax;
        c.esp = esp;
        c.ecx = regs[2];
        c.edx = edx;
        break;
    }
    case 0x1e7be0: ok = ssx_leaf<0x1e7be0>(c); break;
    case 0x232150: ok = ssx_leaf<0x232150>(c); break;
    case 0x2320a0: ok = ssx_leaf<0x2320a0>(c); break;
    }
    if (!ok || c.ebp != 0xa5a5a5a5)
        __builtin_trap();
    regs[0] = c.esp;
    regs[1] = c.eax;
    regs[2] = c.ecx;
    regs[3] = c.edx;
    memcpy(st, c.st, sizeof c.st);
    memcpy(mm, c.mm, sizeof c.mm);
    memcpy(xmm, c.xmm, sizeof c.xmm);
}

#if SSX_WINDOW
// Only RAM and the contiguous heap are linear. Mirrors, unmapped space, the
// tiled view and devices have to reach the page map.
static bool window_ranges() {
    for (uint32_t a : {0x0u, 0x24b0d8u, 0x03ffffffu, 0x80000000u, 0x83ffffffu})
        if (!ssx_linear(a)) return false;
    for (uint32_t a : {0x04000000u, 0x08000000u, 0x7fffffffu, 0x84000000u, 0xf0000000u, 0xfd000000u,
                       0xfe800000u, 0xff000000u, 0xffffffffu})
        if (ssx_linear(a)) return false;
    uint8_t* base = ssx_ptr(0);
    X86_MEM32(0x4900) = 0;
    SsxRam<uint32_t>{base, 0x80004901} = 0x5566;
    const auto old_page = g_xbox_pagemap[0x040];
    g_xbox_pagemap[0x040] = uintptr_t(base) - 0x04000000u;
    const bool mirror = uint32_t(SsxRam<uint32_t>{base, 0x04004901}) == 0x5566 &&
                        ssx_vec(base, 0x04004901) == base + 0x4901;
    g_xbox_pagemap[0x040] = old_page;
    return mirror && uint32_t(SsxRam<uint32_t>{base, 0x4901}) == 0x5566 &&
           ssx_vec(base, 0x80004901) == base + 0x80004901u;
}
#endif

extern "C" int sdk_scalars() {
#if SSX_WINDOW
    if (!window_ranges())
        return 24;
#endif
    // Compare forward, reverse and aliased uploads with guest REP MOVSD.
    for (unsigned n = 0; n <= 64; ++n) {
        for (unsigned mode = 0; mode < 4; ++mode) {
            X86Context ref{}, got{};
            ref.ecx = got.ecx = n;
            ref.df = got.df = mode == 1;
            ref.esi = 0x500100;
            ref.edi = mode < 2 ? 0x500300 : 0x500104;
            got.esi = ref.esi + 0x1000;
            got.edi = ref.edi + 0x1000 + (mode == 3 ? 0x80000000u : 0);
            for (unsigned i = 0; i < 1024; ++i)
                ssx_ptr(0x500000)[i] = ssx_ptr(0x501000)[i] = i * 19 + (i >> 7);
            ssx_rep<true>(ref, 4);
            ssx_upload_words(got);
            if (memcmp(ssx_ptr(0x500000), ssx_ptr(0x501000), 1024) ||
                got.esi != ref.esi + 0x1000 || got.ecx ||
                got.edi != ref.edi + 0x1000 + (mode == 3 ? 0x80000000u : 0))
                return 20;
        }
    }
    native_leaves = true;
    X86Context c{};
    c.esp = 0x600000;
    c.ecx = 0x510000;
    X86_MEMF32(0x2e0ffc) = 255.0f;
    X86_MEMF32(0x2820b0) = 0.0f;
    X86_MEMF32(c.ecx) = -2.0f;
    X86_MEMF32(c.ecx + 4) = 0.5f;
    X86_MEMF32(c.ecx + 8) = 2.0f;
    X86_MEMF32(c.ecx + 12) = 1.0f;
    if (!ssx_leaf<0x13b2e0>(c) || c.eax != 0x007fffff || c.edx || c.fsw != 0x4000 || c.esp != 0x600004)
        return 1;
    // Compare the vector pack against the former scalar conversion over
    // raw float bit patterns, including NaNs, infinities and byte boundaries.
    uint32_t seed = 7;
    const uint32_t edges[] = {0, 0x80000000, 0x3f800000, 0x3f7fffff,
                              0x7f800000, 0xff800000, 0x7fc00000, 0x7f800001};
    for (unsigned j = 0; j < 32768; ++j) {
        uint32_t expected = 0, high = 0, status = 0;
        for (unsigned i = 0; i < 4; ++i) {
            seed = seed * 1664525u + 1013904223u;
            uint32_t bits = j < 8 ? edges[(j + i) % 8] : seed;
            X86_MEM32(c.ecx + i * 4) = bits;
            float input;
            memcpy(&input, &bits, sizeof input);
            float x = float(double(input) * 255.0);
            float limit = x < 0.f ? 0.f : 255.f;
            status = x != x ? 0x4500 : x < limit ? 0x100 : x > limit ? 0 : 0x4000;
            x = x < 0.f ? 0.f : x > 255.f ? 255.f : x;
            int64_t value = x == x ? int64_t(x) : INT64_MIN;
            expected = (expected << 8) | uint32_t(value);
            high = uint32_t(uint64_t(value) >> 32);
        }
        uint32_t eax = 1, edx = 2, esp = 3;
        if (!ssx_direct<0x13b2e0>(c, eax, c.ecx, edx, esp) || eax != expected ||
            edx != high || esp != 7 || c.fsw != status || c.esp != 0x600004)
            return 14;
    }
    X86_MEMF32(0x2e0ffc) = 1.f;
    if (ssx_leaf<0x13b2e0>(c) || c.esp != 0x600004)
        return 15;
    X86_MEMF32(0x2e0ffc) = 255.f;
    c.top = 7;
    c.st[7] = -12.75;
    if (!ssx_leaf<0x212388>(c) || c.eax != uint32_t(-12) || c.edx != UINT32_MAX || c.top)
        return 2;
    c.st[0] = __builtin_nan("");
    if (!ssx_leaf<0x212388>(c) || c.eax || c.edx != 0x80000000 || c.top != 1)
        return 3;
    c.ecx = 253;
    if (ssx_leaf<0x232150>(c))
        return 4;
    // Check an unaligned low stack and a mapped high stack, including
    // push esp (the value must be read before decrementing the pointer).
    uint8_t* base = ssx_ptr(0);
    uint32_t x86_esp = 0x600003;
    X86_PUSHL(x86_esp);
    if (x86_esp != 0x5fffff || ssx_stack_load(base, x86_esp) != 0x600003)
        return 5;
    const auto old_page = g_xbox_pagemap[0x800];
    g_xbox_pagemap[0x800] = uintptr_t(base) - 0x80000000u;
    X86Context& ctx = c;
    c.esp = 0x80004004;
    X86_PUSH32(c.esp);
    bool mapped = c.esp == 0x80004000 && ssx_stack_load(base, c.esp) == 0x80004004 &&
                  uint32_t(X86_MEM32(0x4000)) == 0x80004004;
    // Post-codegen RAM operands still use packed loads, the high map and
    // both MMIO halves. Test proxy assignment as well as scalar access.
    SsxRam<uint32_t>{base, 0x4801} = 0x1234abcd;
    SsxRam<uint32_t>{base, 0x80004809} = SsxRam<uint32_t>{base, 0x4801};
    if (uint32_t(X86_MEM32(0x4809)) != 0x1234abcd ||
        uint32_t(SsxRam<uint32_t>{base, 0x80004801}) != 0x1234abcd)
        return 21;
    SsxRam<float>{base, 0x4805} = -1.25f;
    if (float(X86_MEMF32(0x4805)) != -1.25f)
        return 22;
    if (uint64_t(SsxRam<uint64_t>{base, 0xfe800050}) != 0xfe800054fe800050ULL)
        return 23;
    SsxRam<uint64_t>{base, 0xfe800050} = 123;
    // Mapped, unaligned arguments. A device operand must defer without
    // touching the local registers, stack or destination.
    uint32_t dst = 0x80004800, lhs = 0x80004600, rhs = 0x80004700;
    uint32_t eax = 0xabc, edx = 0xdef, esp = 0x80004001;
    X86_MEM32(esp + 4) = dst;
    X86_MEM32(esp + 8) = 0xfe800000;
    X86_MEM32(dst) = 42;
    if (ssx_direct<0x149a80>(c, eax, lhs, edx, esp) || eax != 0xabc || edx != 0xdef ||
        esp != 0x80004001 || uint32_t(X86_MEM32(dst)) != 42)
        return 16;
    X86_MEM32(esp + 8) = rhs;
    for (unsigned i = 0; i < 16; ++i) {
        X86_MEMF32(lhs + i * 4) = i % 5 == 0 ? 1.f : 0.f;
        X86_MEMF32(rhs + i * 4) = float(i + 1);
    }
    if (!ssx_direct<0x149a80>(c, eax, lhs, edx, esp) || eax != dst || edx != 0xdef ||
        esp != 0x8000400d || memcmp(ssx_ptr(dst), ssx_ptr(rhs), 64))
        return 17;
    // A later stream can require destruction. Leave every reference and
    // the scheduler budget intact so the guest can replay the whole call.
    int budget = 2;
    c.host = &budget;
    X86_MEM32(0x24b0d8) = 0x420000;
    X86_MEM32(0x420af4) = 2;
    X86_MEM32(0x420af8) = 0x430000;
    X86_MEM32(0x420b04) = 0x430010;
    X86_MEM32(0x430000) = 0x80001;
    X86_MEM32(0x430010) = 0x80000;
    if (ssx_unbind_streams(c) || budget != 2 || uint32_t(X86_MEM32(0x430000)) != 0x80001)
        return 18;
    budget = 1;
    X86_MEM32(0x430010) = 0x80001;
    if (ssx_unbind_streams(c) || budget != 1 || uint32_t(X86_MEM32(0x420af4)) != 2)
        return 19;
    uint32_t result = 0, sp = 0x600000;
    X86_MEM32(0x24b0e0) = 0x80004100;
    X86_MEM32(0x24b0e4) = 0x80004110;
    if (!ssx_method(c, base, result, 0x1234, 56, sp) || budget || sp != 0x600004 ||
        result != 0x80004108 || uint32_t(X86_MEM32(0x24b0e0)) != result ||
        uint32_t(X86_MEM32(0x4100)) != 0x1234 || uint32_t(X86_MEM32(0x4104)) != 56)
        return 10;
    budget = 2;
    if (ssx_method(c, base, result, 0, 0, sp) || budget != 2 || sp != 0x600004)
        return 11;
    budget = 0;
    X86_MEM32(0x24b0e4) = 0x80005000;
    if (ssx_method(c, base, result, 0, 0, sp) || budget || sp != 0x600004)
        return 12;
    budget = 1;
    X86_MEM32(0x24b0e0) = 0xfe800000;
    X86_MEM32(0x24b0e4) = 0xfe810000;
    if (ssx_method(c, base, result, 0, 0, sp) || budget != 1 || sp != 0x600004 ||
        result != 0x80004108 || uint32_t(X86_MEM32(0x24b0e0)) != 0xfe800000)
        return 13;
    g_xbox_pagemap[0x800] = old_page;
    if (!mapped)
        return 6;
    // A mapped stack may point into the device aperture. The MMIO stub
    // returns the address, including for each half of a 64-bit load.
    if (ssx_stack_load(base, 0xfe800040) != 0xfe800040 ||
        uint64_t(X86_MEM64(0xfe800050)) != 0xfe800054fe800050ULL)
        return 7;
    ssx_stack_store(base, 0xfe800040, 42);
    X86_MEM64(0xfe800050) = 123;
    // Dirty state and short rings must defer without consuming the call.
    c.esp = 0x600000;
    c.df = 0;
    X86_MEM32(c.esp + 4) = 0x501000;
    X86_MEM32(c.esp + 8) = 3;
    X86_MEM32(c.esp + 12) = 0x502000;
    X86_MEM32(0x24b0d8) = 0x500000;
    X86_MEM32(0x24ac38) = 1;
    X86_MEM32(0x500000) = 0x540000;
    X86_MEM32(0x500004) = 0x540000;
    if (ssx_leaf<0x231470>(c) || ssx_leaf<0x232fc0>(c) || c.esp != 0x600000 ||
        uint32_t(X86_MEM32(0x24ac38)) != 1 || uint32_t(X86_MEM32(0x500000)) != 0x540000)
        return 8;
    native_leaves = false;
    return ssx_leaf<0x212388>(c) || ssx_direct<0x13b2e0>(c, eax, lhs, edx, esp) ||
           ssx_direct<0x149a80>(c, eax, lhs, edx, esp);
}

#ifdef TEST_MATERIAL
static bool sdk_stream_hit;
#include "material.h"

extern "C" int sdk_stream_update(uint32_t* regs, int* budget) {
    native_leaves = true;
    sdk_stream_hit = false;
    X86Context c{};
    c.host = budget;
    c.esp = regs[0];
    c.eax = regs[1];
    c.ecx = regs[2];
    c.edx = regs[3];
    c.ebx = regs[4];
    c.esi = regs[5];
    c.edi = regs[6];
    c.ebp = regs[7];
    xbe_sub_002381C0(c, ssx_ptr(0));
    if (c.ebx != regs[4] || c.esi != regs[5] || c.edi != regs[6] || c.ebp != regs[7])
        __builtin_trap();
    regs[0] = c.esp;
    regs[1] = c.eax;
    regs[2] = c.ecx;
    regs[3] = c.edx;
    return sdk_stream_hit;
}
#endif
