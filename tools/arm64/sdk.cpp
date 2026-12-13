// Feed the same fixtures as check.c through the SDK register ABI.
#include "xbe/leaf.h"

extern "C" void sdk_draw_math(unsigned pc, uint32_t* regs, void* mm) {
    native_leaves = true;
    X86Context c{};
    c.esp = regs[0];
    c.eax = regs[1];
    c.ecx = regs[2];
    c.edx = regs[3];
    c.ebp = 0xa5a5a5a5;
    memcpy(c.mm, mm, sizeof c.mm);
    bool ok = false;
    switch (pc) {
    case 0x149a80: ok = ssx_leaf<0x149a80>(c); break;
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
    memcpy(mm, c.mm, sizeof c.mm);
}

extern "C" int sdk_scalars() {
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
    g_xbox_pagemap[0x800] = old_page;
    if (!mapped)
        return 6;
    native_leaves = false;
    return ssx_leaf<0x212388>(c);
}
