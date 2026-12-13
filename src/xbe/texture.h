#pragma once
#include "leaf.h"

// PAL texture lookup (200FC0) + SetTexture (22FAF0).
// Let the translation handle final releases, ring wraps and non-RAM
// resources. All checks precede the first reference or command write.
static inline bool ssx_bind_texture(X86Context& c, uint8_t* base) {
    const uint32_t sp = c.esp, renderer = c.ecx;
    if (!native_leaves || sp < 48 || sp > 0x03fffff4 || !ssx_ram(renderer, 0x36f8)) return false;
    int32_t id = ssx_stack_load(base, sp + 4);
    if (id > 2048) id = 0;
    uint32_t stage = ssx_stack_load(base, sp + 8);
    if (stage >= 4) return false;
    uint32_t slot = id < 0 ? 0u : uint32_t(X86_MEM32(renderer + 0x16f4 + 4 * id));
    if (!ssx_ram(slot, 20)) return false;
    uint32_t tex = slot ? uint32_t(X86_MEM32(slot + 16)) : 0;
    uint32_t dev = X86_MEM32(0x24b0d8);
    if (!ssx_ram(dev, 0xf88) || !ssx_ram(tex, 20)) return false;
    uint32_t binding = dev + 0xf78 + 4 * stage, old = X86_MEM32(binding);
    uint32_t put = X86_MEM32(dev);
    if (!ssx_ram(old, 12) || !ssx_ram(put, 36) || (put & 3) || put >= uint32_t(X86_MEM32(dev + 4)))
        return false;
    uint32_t refs = old ? uint32_t(X86_MEM32(old)) - 0x80000 : 0;
    if (old && !(refs & 0x78ffff)) return false;

    // Preserve the two guest stack frames and the flags from the lookup.
    const uint32_t args[] = {uint32_t(id), c.ebp, stage, dev, old, 0x200ff6, stage, tex, c.edi, c.esi, c.ebx};
    memcpy(base + sp - 44, args, sizeof args);
    uint32_t test = id < 0 ? uint32_t(id) : slot;
    c.sf = test >> 31;
    c.zf = test == 0;
    c.pf = X86_PARITY(test);
    c.cf = c.of = 0;
    if (old) {
        X86_MEM32(old + 8) = uint32_t(X86_MEM32(dev + 44));
        X86_MEM32(old) = c.ecx = refs;
    }
    X86_MEM32(binding) = tex;
    uint32_t key = dev + 12 + stage * 4, offset = stage * 64;
    // Each stage occupies 0x40 bytes of NV2A texture methods.
    uint32_t* cmd = reinterpret_cast<uint32_t*>(ssx_ptr(put));
    if (!tex) {
        *cmd++ = c.edx = 0x41b0c + offset;
        *cmd = 0;
        X86_MEM32(dev) = put + 8;
        X86_MEM32(key) = 0x80000000;
        X86_MEM32(0x24ac38) = c.eax = uint32_t(X86_MEM32(0x24ac38)) | 0x4800;
    } else {
        ssx_stack_store(base, sp - 48, renderer);
        X86_MEM32(tex) = uint32_t(X86_MEM32(tex)) + 0x80000;
        uint32_t format = X86_MEM32(tex + 12), size = X86_MEM32(tex + 16);
        *cmd++ = 0x81b00 + offset;
        *cmd++ = c.edx = X86_MEM32(tex + 4);
        *cmd++ = format;
        put += 12;
        if (size) {
            // Linear textures also need pitch and dimensions.
            uint32_t height = ((size >> 12) & 4095) + 1;
            ssx_stack_store(base, sp - 20, height);
            *cmd++ = 0x41b10 + offset;
            *cmd++ = c.edx = ((size >> 24) + 1) << 22;
            *cmd++ = 0x41b1c + offset;
            *cmd++ = (((size & 4095) + 1) << 16) | height;
            put += 16;
        }
        c.ecx = X86_MEM32(key);
        c.eax = format & 0x20f4;
        if (c.eax != c.ecx) {
            // The XDK maps formats 0x2a through 0x31 to one cached flag.
            uint32_t type = format & 0xff00;
            X86_MEM32(key) = (format & 0xf4) | (type >= 0x2a00 && type <= 0x3100 ? 0x40000000 : 0);
            X86_MEM32(0x24ac38) = c.ecx = uint32_t(X86_MEM32(0x24ac38)) | 0x4000;
            c.eax = old;
            if (!old) {
                *cmd++ = 0x41b0c + offset;
                *cmd = X86_MEM32(dev + 0x770 + 4 * stage);
                put += 8;
                X86_MEM32(0x24ac38) = c.eax = c.ecx | 0x800;
            }
        }
        X86_MEM32(dev) = put;
    }
    X86_MEM16(renderer + 0xee8 + 2 * stage) = id;
    c.esp += 12;
    return true;
}
