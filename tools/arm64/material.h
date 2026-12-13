// The generated reference includes the original texture lookup, SetTexture
// and pushbuffer writes. Unrelated material state changes must fall back.
#include "xbe/material.h"
#include "xbe/texture.h"
#include "material_ref.h"

X86_FUNC(xbe_sub_00200FC0) {
    if (!ssx_bind_texture(ctx, base))
        __builtin_trap();
}

static X86Func* getter_table[] = {xbe_sub_001E0930};
X86Func* const* x86_icall_table = getter_table;
uint32_t x86_icall_lo = 0x1e0930, x86_icall_count = 1;
struct DrawTrace {
    uint32_t calls[128][8], count;
    X86Context cpu;
    int budget;
    uint8_t stack[32];
};
static DrawTrace* trace;
void x86_icall(X86Context& c, uint8_t* base, uint32_t target) {
    if (!trace || trace->count >= 128)
        __builtin_trap();
    uint32_t args[] = {target, c.eax, c.ecx, c.edx, c.esi, c.edi,
                       ssx_stack_load(base, c.esp), ssx_stack_load(base, c.esp + 4)};
    memcpy(trace->calls[trace->count++], args, sizeof args);
    c.eax = 0xcafe1234;
    c.ecx = target;
    c.edx = trace->count;
    c.esp += 8;
}

static void draw_run(DrawTrace& result, int& budget, unsigned length, bool native) {
    memset(&result, 0, sizeof result);
    trace = &result;
    uint8_t* base = ssx_ptr(0);
    constexpr uint32_t pool = 0x480000, sp = 0x600000;
    auto& c = result.cpu;
    c.host = &budget;
    budget = 100;
    c.esp = sp;
    c.ecx = 0x300000;
    c.esi = 42;
    c.edi = 43;
    memset(base + sp - 16, 0x35, 32);
    X86_MEM32(sp + 4) = pool;
    X86_MEM32(c.ecx) = 0x290000;
    X86_MEM32(c.ecx + 0x81b0) = pool;
    X86_MEM32(0x2900f8) = 0x1eb1d0;
    for (unsigned i = 0; i < length; ++i) {
        uint32_t entry = pool + 36 * (i * 13 % 64);
        X86_MEM32(entry) = 0x490000 + i * 4;
        X86_MEM32(0x490000 + i * 4) = 0x4a0000 + i * 4;
        X86_MEM32(0x4a0000 + i * 4) = 0x180000 + i;
        X86_MEM16(entry + 32) = i + 1 == length ? 0xffff : (i + 1) * 13 % 64;
    }
    if (native)
        ssx_draw_chain(c, base);
    else
        xbe_sub_001EE440(c, base);
    memcpy(result.stack, base + sp - 16, 32);
    result.budget = budget;
    trace = nullptr;
}

struct MaterialResult {
    X86Context cpu;
    int budget;
    uint8_t stack[128], material[20], device[0x1000], textures[256], commands[192];
    uint32_t dirty;
};

static int material_run(MaterialResult& result, int& budget, unsigned j, bool native) {
    const uint32_t renderer = 0x300000, vt = 0x290000, sp = 0x600000;
    const uint32_t src = 0x401000, cache = renderer + 0xedc;
    const uint32_t device = 0x420000, textures = 0x430000, put = 0x450000;
    uint8_t* base = ssx_ptr(0);
    memset(&result, 0, sizeof result);
    auto& c = result.cpu;
    c.host = &budget;
    budget = 4 + j % 32;
    c.edi = j * 7;
    c.ebx = j + 1;
    c.esi = j + 2;
    c.ebp = j + 3;
    c.ecx = renderer;
    c.esp = sp;
    c.fsw = 0x4000;
    memset(base + sp - 112, 0x43, 128);
    memset(base + device, 0, 0x1000);
    memset(base + put, 0x45, 192);
    memset(base + textures, 0, 256);
    X86_MEM32(sp + 4) = src;
    X86_MEM32(renderer) = vt;
    X86_MEM32(vt + 0x100) = 0x1e0930;
    X86_MEM32(0x24b0d8) = device;
    X86_MEM32(device) = put;
    X86_MEM32(device + 4) = put + 192;
    X86_MEM32(0x24ac38) = j;
    X86_MEMF32(0x2e0ffc) = 255.f;
    X86_MEMF32(0x2820b0) = 0.f;
    for (unsigned i = 0; i < 3; ++i) {
        uint32_t word = (j + i) * 2654435761u;
        X86_MEM32(src + 4 * i) = word;
        X86_MEM32(cache + 4 * i) = i == 2 ? word ^ 0x80 : word;
    }
    for (unsigned i = 0; i < 4; ++i) {
        uint32_t color = renderer + 0xf1c + ((uint32_t(X86_MEM32(src)) >> 25) & 16) + i * 4;
        float value = float(int((i + j) % 12) - 3) / 5.f;
        X86_MEMF32(color) = value;
        X86_MEMF32(color + 32) = value;
        uint16_t id = (j & (16 << i)) ? i + 1 : 0xffff;
        // Exercise ID clamping, missing slots and same-resource rebinds.
        if (j & 1024 && i == 1 && id == 2)
            id = 2049;
        X86_MEM16(src + 12 + i * 2) = id;
        X86_MEM16(cache + 12 + i * 2) = j & (1 << i) ? 42 : id;
        uint32_t texture = textures + 32 * i, slot = 0x440000 + 32 * i;
        X86_MEM32(renderer + 0x16f4 + 4 * (i + 1)) = slot;
        if (j & 1024) {
            if (i == 1) X86_MEM32(renderer + 0x16f4) = slot;
            if (i == 2) X86_MEM32(renderer + 0x16f4 + 12) = 0;
        }
        X86_MEM32(slot + 16) = texture;
        X86_MEM32(texture) = 1;
        X86_MEM32(texture + 4) = j << 8;
        X86_MEM32(texture + 12) = j << 4;
        X86_MEM32(texture + 16) = j & 256 ? 0x07102010 : 0;
        X86_MEM32(texture + 128) = 0x80001;
        if (j & 512)
            X86_MEM32(device + 0xf78 + 4 * i) = texture + 128;
        if ((j & 1536) == 1536 && i == 3) {
            X86_MEM32(texture) = 0x80001;
            X86_MEM32(device + 0xf78 + 4 * i) = texture;
        }
    }
    if (native) {
        if (!ssx_material(c, base))
            return 1;
    } else {
        xbe_sub_001EB1D0(c, base);
    }
    result.budget = budget;
    memcpy(result.stack, base + sp - 112, sizeof result.stack);
    memcpy(result.material, base + cache, sizeof result.material);
    memcpy(result.device, base + device, sizeof result.device);
    memcpy(result.textures, base + textures, sizeof result.textures);
    memcpy(result.commands, base + put, sizeof result.commands);
    result.dirty = X86_MEM32(0x24ac38);
    return 0;
}

extern "C" int sdk_material() {
    native_leaves = true;
    static MaterialResult expected, actual;
    int budget;
    for (unsigned i = 0; i < 2048; ++i) {
        material_run(expected, budget, i, false);
        if (material_run(actual, budget, i, true))
            return 1;
        if (memcmp(&expected, &actual, sizeof actual))
            return 2000 + i;
    }
    // Use the last matching material as the starting point for each miss.
    uint8_t* base = ssx_ptr(0);
    X86Context c{};
    c.ecx = 0x300000;
    c.esp = 0x600000;
    c.host = &budget;
    budget = 4;
    auto declines = [&]() {
        X86Context before = c;
        int remaining = budget;
        uint8_t stack[32];
        memcpy(stack, base + c.esp - 32, 32);
        return !ssx_material(c, base) && !memcmp(&before, &c, sizeof c) &&
               budget == remaining && !memcmp(stack, base + c.esp - 32, 32);
    };
    uint32_t color = c.ecx + 0xf1c + ((uint32_t(X86_MEM32(0x401000)) >> 25) & 16);
    uint32_t fields[] = {0x401000, 0x401004, 0x401008, color, 0x290100};
    for (uint32_t addr : fields) {
        uint32_t old = X86_MEM32(addr);
        X86_MEM32(addr) = old ^ 1;
        if (!declines())
            return 1100;
        X86_MEM32(addr) = old;
    }
    X86_MEM32(c.esp + 4) = c.esp - 20;
    memcpy(base + c.esp - 20, base + 0x401000, 20);
    if (!declines())
        return 1101;
    X86_MEM32(c.esp + 4) = 0x401000;
    budget = 3;
    if (!declines())
        return 1102;
    budget = 4;
    native_leaves = false;
    if (!declines())
        return 1103;
    native_leaves = true;
    // A final release or ring wrap must fall back before dropping a reference.
    X86_MEM32(c.esp + 4) = 1;
    X86_MEM32(c.esp + 8) = 0;
    X86_MEM32(0x430000) = 0x80000;
    if (ssx_bind_texture(c, base) || uint32_t(X86_MEM32(0x430000)) != 0x80000)
        return 1104;
    X86_MEM32(0x430000) = 0x80001;
    X86_MEM32(0x420004) = uint32_t(X86_MEM32(0x420000));
    if (ssx_bind_texture(c, base) || uint32_t(X86_MEM32(0x430000)) != 0x80001)
        return 1105;
    static DrawTrace reference, chain;
    for (unsigned n = 1; n <= 64; ++n) {
        draw_run(reference, budget, n, false);
        draw_run(chain, budget, n, true);
        if (chain.count != 2 * n || memcmp(&reference, &chain, sizeof chain))
            return 1200 + n;
    }
    return 0;
}
