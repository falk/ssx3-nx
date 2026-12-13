#pragma once
#include "leaf.h"

X86_EXTERN_FUNC(xbe_sub_00200FC0);

// PAL sub_001EB1D0 applies a material to the renderer. When the pipeline
// words and color match, only the four texture bindings may need work.
// Leave state changes, alternate virtual getters and unusual stacks to the
// complete translation. No guest state changes before the last guard.
static inline bool ssx_material(X86Context& c, uint8_t* ram) {
    constexpr uint32_t getter = 0x1e0930;
    const uint32_t renderer = c.ecx, sp = c.esp;
    if (!native_leaves || !c.host || !x86_icall_table || sp < 32 || sp > 0x03fffff8 ||
        !ssx_ram(renderer, 0xf5c) || *static_cast<int*>(c.host) < 4)
        return false;
    const uint32_t src = ssx_stack_load(ram, sp + 4);
    const uint32_t vt = X86_MEM32(renderer);
    if (!ssx_ram(src, 20) || !ssx_ram(vt, 0x104) || uint32_t(X86_MEM32(vt + 0x100)) != getter)
        return false;
    // The guest pushes four saved registers and reuses the next three
    // words for arguments and return addresses.
    auto overlaps = [sp](uint32_t p, uint32_t n) { p &= 0x7fffffffu; return p < sp && p + n > sp - 32; };
    if (overlaps(src, 20) || overlaps(renderer, 0xf5c) || overlaps(vt, 0x104))
        return false;
    const uint32_t state = renderer + 0xedc;
    const uint32_t flags = X86_MEM32(src);
    if (flags != uint32_t(X86_MEM32(state)) ||
        uint32_t(X86_MEM32(src + 4)) != uint32_t(X86_MEM32(state + 4)) ||
        ((uint32_t(X86_MEM32(src + 8)) ^ uint32_t(X86_MEM32(state + 8))) & 31))
        return false;
    const uint32_t color = renderer + 0xf1c + ((flags >> 25) & 16);
    if (memcmp(ssx_ptr(color), ssx_ptr(color + 32), 16))
        return false;
    // Equal inputs give the same packed color. The second conversion
    // leaves its x87 status and EDX live at the first texture call.
    uint32_t color_sp = sp - 20;
    if (!ssx_direct<0x13b2e0>(c, c.eax, color + 32, c.edx, color_sp))
        return false;

    ssx_push(ram, c.esp, c.ebx);
    ssx_push(ram, c.esp, c.ebp);
    ssx_push(ram, c.esp, c.esi);
    ssx_push(ram, c.esp, c.edi);
    c.ebx = src;
    c.edi = renderer;
    c.ebp = 0;
    c.esi = 12;
    do {
        ssx_loop(c);
        // Recheck the target after a bind or a scheduler yield. A changed
        // target must run exactly once, without replaying earlier stages.
        c.eax = X86_MEM32(c.edi);
        c.ecx = c.edi;
        uint32_t target = X86_MEM32(c.eax + 0x100);
        ssx_push(ram, c.esp, 0x1ebb4f);
        if (target == getter) {
            c.last_icall = getter;
            c.eax = c.ecx + 0xedc;
            c.esp += 4;
        } else {
            x86_icall_fast(c, ram, target);
        }
        uint16_t id = X86_MEM16(c.ebx + c.esi);
        c.ecx = (c.ecx & 0xffff0000) | id;
        if (uint16_t(X86_MEM16(c.eax + c.esi)) != id) {
            ssx_push(ram, c.esp, c.ebp);
            ssx_push(ram, c.esp, uint32_t(int16_t(id)));
            c.ecx = c.edi;
            ssx_push(ram, c.esp, 0x1ebb65);
            xbe_sub_00200FC0(c, ram);
        }
        c.esi += 2;
        ++c.ebp;
    } while (c.esi < 20);

    // Keep word order for overlapping materials and the live return values.
    const uint32_t dst = c.edi + 0xedc;
    c.edx = X86_MEM32(c.ebx);
    X86_MEM32(dst) = c.edx;
    c.eax = X86_MEM32(c.ebx + 4);
    X86_MEM32(dst + 4) = c.eax;
    c.ecx = X86_MEM32(c.ebx + 8);
    X86_MEM32(dst + 8) = c.ecx;
    c.edx = X86_MEM32(c.ebx + 12);
    X86_MEM32(dst + 12) = c.edx;
    c.eax = X86_MEM32(c.ebx + 16);
    X86_MEM32(dst + 16) = c.eax;
    c.edi = ssx_stack_load(ram, c.esp);
    c.esi = ssx_stack_load(ram, c.esp + 4);
    c.ebp = ssx_stack_load(ram, c.esp + 8);
    c.ebx = ssx_stack_load(ram, c.esp + 12);
    c.esp += 24;
    return true;
}

// PAL sub_001EE440. Enter only after ssx_draw_entry validates the chain.
// The head and linked entries have distinct guest call sites and live EAX.
static inline void ssx_draw_chain(X86Context& c, uint8_t* ram) {
    ssx_push(ram, c.esp, c.esi);
    ssx_push(ram, c.esp, c.edi);
    c.edi = ssx_stack_load(ram, c.esp + 12);
    c.esi = c.ecx;
    c.eax = X86_MEM32(c.esi);
    uint32_t vt = c.eax;
    bool head = true;
    for (;;) {
        ssx_push(ram, c.esp, c.edi + 4);
        c.ecx = c.esi;
        uint32_t apply = X86_MEM32(vt + 0xf8);
        ssx_push(ram, c.esp, head ? 0x1ee456 : 0x1ee48d);
        x86_icall_fast(c, ram, apply);

        c.ecx = X86_MEM32(c.edi);
        c.edx = X86_MEM32(c.ecx);
        ssx_push(ram, c.esp, c.esi);
        uint32_t draw = X86_MEM32(c.edx);
        ssx_push(ram, c.esp, head ? 0x1ee45d : 0x1ee494);
        x86_icall_fast(c, ram, draw);

        uint16_t next = X86_MEM16(c.edi + 32);
        c.eax = (head ? c.eax & 0xffff0000 : 0) | next;
        if (next == 0xffff)
            break;
        ssx_loop(c);
        // Callbacks can replace the entry pool or renderer vtable.
        uint32_t pool = X86_MEM32(c.esi + 0x81b0);
        vt = c.edx = X86_MEM32(c.esi);
        c.edi = pool + 36 * next;
        c.eax = c.edi + 4;
        head = false;
    }
    c.edi = ssx_stack_load(ram, c.esp);
    c.esi = ssx_stack_load(ram, c.esp + 4);
    c.esp += 16;
}
