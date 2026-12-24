// Adapt the SDK's explicit CPU state to the SSX platform's per-thread state.
#include "cpu/x86_ops.h"
#include "material.h"
#include "texture.h"
#include <cstdio>
#include <cstdlib>
#include <time.h>

using Host = void (*)();
extern "C" {
extern __thread uint32_t g_eax, g_ecx, g_edx, g_ebx, g_esp, g_ebp, g_esi, g_edi;
extern __thread int g_loop_budget;
int ssx_list_full(uint32_t, uint32_t);
int ssx_draw_entry(uint32_t, uint32_t);
extern __thread uint32_t g_seh_ebp, g_fs_base;
extern __thread int g_df, g_fp_top;
extern __thread uint16_t g_fp_control_word, g_fp_cc;
extern __thread double g_fp_stack[8];
extern uint8_t* g_xbox_ram_host;
Host recomp_lookup_kernel(uint32_t);
Host recomp_lookup_manual(uint32_t);
void recomp_icall_fail_log(uint32_t);
void recomp_debug_service(uint32_t service, uint32_t arg_va);
#define DECLARE(n)                                                                                           \
    extern __thread X86Xmm g_xmm##n;                                                                         \
    extern __thread uint64_t g_mm##n;
DECLARE(0) DECLARE(1) DECLARE(2) DECLARE(3) DECLARE(4) DECLARE(5) DECLARE(6) DECLARE(7)
#undef DECLARE
}

static void load(X86Context& c) {
    c.eax = g_eax;
    c.ecx = g_ecx;
    c.edx = g_edx;
    c.ebx = g_ebx;
    c.esp = g_esp;
    c.edi = g_edi;
    c.esi = g_esi;
    c.ebp = g_ebp;
    c.fs_base = g_fs_base;
    c.df = g_df;
    c.top = g_fp_top;
    c.fcw = g_fp_control_word;
    c.fsw = g_fp_cc;
    memcpy(c.st, g_fp_stack, sizeof c.st);
#define LOAD(n)                                                                                              \
    c.xmm[n] = g_xmm##n;                                                                                     \
    c.mm[n] = g_mm##n;
    LOAD(0) LOAD(1) LOAD(2) LOAD(3) LOAD(4) LOAD(5) LOAD(6) LOAD(7)
#undef LOAD
}

static void save(const X86Context& c) {
    g_eax = c.eax;
    g_ecx = c.ecx;
    g_edx = c.edx;
    g_ebx = c.ebx;
    g_esp = c.esp;
    g_edi = c.edi;
    g_esi = c.esi;
    g_seh_ebp = g_ebp = c.ebp;
    g_df = c.df;
    g_fp_top = c.top;
    g_fp_control_word = c.fcw;
    g_fp_cc = c.fsw;
    memcpy(g_fp_stack, c.st, sizeof c.st);
#define SAVE(n)                                                                                              \
    g_xmm##n = c.xmm[n];                                                                                     \
    g_mm##n = c.mm[n];
    SAVE(0) SAVE(1) SAVE(2) SAVE(3) SAVE(4) SAVE(5) SAVE(6) SAVE(7)
#undef SAVE
}

static void host_call(X86Context& c, Host fn) {
    save(c);
    fn();
    // The C port publishes its own frame pointer in TLS. Guest callers
    // expect the incoming EBP restored by the callee on return.
    g_seh_ebp = g_ebp = c.ebp;
    load(c);
}

// A strong definition wins over the SDK's weak function alias at every call.
// The C implementation can still call its original through the _gen adapter.
static bool native_material;
bool ssx_native_terrain;
#define SSX_NATIVE(addr, name)                                                                               \
    extern "C" void name();                                                                                  \
    X86_EXTERN_FUNC(__imp__xbe_sub_##addr);                                                                  \
    X86_FUNC(xbe_sub_##addr) {                                                                               \
        /* Visibility visitors share the C port's list limits and return with ret 8. */                      \
        if constexpr (0x##addr == 0xd1ea0 || 0x##addr == 0xd1ff0 || 0x##addr == 0xd2490 ||                   \
                      0x##addr == 0xd2060 || 0x##addr == 0xd2230 || 0x##addr == 0xd3540) {                   \
            if (!ssx_list_full(0x##addr, ctx.ecx))                                                           \
                return __imp__xbe_sub_##addr(ctx, base);                                                     \
            ctx.esp += 12;                                                                                   \
            return;                                                                                          \
        }                                                                                                    \
        /* Validate every chain, but keep the caller's live SDK context. */                                  \
        if constexpr (0x##addr == 0x1ee440) {                                                                \
            if (ssx_draw_entry(ctx.ecx, ssx_stack_load(base, ctx.esp + 4))) {                                \
                if (native_material && native_leaves)                                                        \
                    return ssx_draw_chain(ctx, base);                                                        \
                return __imp__xbe_sub_##addr(ctx, base);                                                     \
            }                                                                                                \
            ctx.esp += 8;                                                                                    \
            return;                                                                                          \
        }                                                                                                    \
        if (ssx_leaf<0x##addr>(ctx))                                                                         \
            return;                                                                                          \
        /* Dirty state and ring wraps need the original guest code. */                                       \
        if constexpr (0x##addr == 0x231470 || 0x##addr == 0x232fc0) {                                        \
            if (native_leaves)                                                                               \
                return __imp__xbe_sub_##addr(ctx, base);                                                     \
        }                                                                                                    \
        host_call(ctx, name);                                                                                \
    }
#include "native.inc"
#undef SSX_NATIVE

X86_EXTERN_FUNC(__imp__xbe_sub_001EB1D0);
X86_FUNC(xbe_sub_001EB1D0) {
    if (!native_material || !ssx_material(ctx, base))
        __imp__xbe_sub_001EB1D0(ctx, base);
}

X86_EXTERN_FUNC(__imp__xbe_sub_00200FC0);
X86_FUNC(xbe_sub_00200FC0) {
    if (!native_material || !ssx_bind_texture(ctx, base))
        __imp__xbe_sub_00200FC0(ctx, base);
}

X86Func* const* x86_icall_table = nullptr;
uint32_t x86_icall_lo = 0, x86_icall_count = 0;

// x86_icall_fast indexes by byte, since x86 entry points can be unaligned.
// Publish the table once, before the first guest instruction can start workers.
// Keep tracing on the slow path so manual hooks retain dispatch priority.
static X86Func** make_dispatch() {
    const char* setting = getenv("SSX3NX_NATIVE_RENDER");
    native_leaves = !(setting && *setting == '0') && !getenv("SSX3NX_XBE_NO_LEAVES");
    const char* material = getenv("SSX3NX_NATIVE_MATERIAL");
    native_material = !material || *material != '0';
    ssx_native_terrain = native_material && native_leaves && !getenv("RECOMP_FRAME_TRACE") &&
                         !getenv("RECOMP_PB_SURVEY") && !getenv("SSX3NX_XBE_NO_TERRAIN");
    const uint32_t count = X86CodeEnd - X86CodeBase;
    auto table = static_cast<X86Func**>(calloc(count, sizeof(X86Func*)));
    if (!table)
        return nullptr;
    for (auto m = X86FuncMappings; m->host; ++m) {
        uint32_t i = m->guest - X86CodeBase;
        if (i < count)
            table[i] = m->host;
    }
    if (!getenv("RECOMP_TRACE_FRAMETIMER") && !getenv("RECOMP_FRAMETIMER_STATS")) {
        x86_icall_table = table;
        x86_icall_lo = X86CodeBase;
        x86_icall_count = count;
    }
    return table;
}

static X86Func* find_guest(uint32_t pc) {
    static X86Func* const* const table = make_dispatch();
    const uint32_t i = pc - X86CodeBase;
    if (table && i < X86CodeEnd - X86CodeBase)
        return table[i];
    if (table)
        return nullptr;
    // Low-memory fallback for hosts without room for the direct table.
    for (auto m = X86FuncMappings; m->host && m->guest <= pc; ++m)
        if (m->guest == pc)
            return m->host;
    return nullptr;
}

extern "C" void ssx_guest(uint32_t pc) {
    X86Func* fn = find_guest(pc);
    X86Context c{};
    load(c);
    c.host = &g_loop_budget;
    c.mxcsr = 0x1f80;
    switch (pc) {
#define SSX_NATIVE(addr, name)                                                                               \
    case 0x##addr:                                                                                           \
        fn = __imp__xbe_sub_##addr;                                                                          \
        break;
#include "native.inc"
#undef SSX_NATIVE
    default:
        break;
    }
    if (!fn)
        x86_trap(c, pc, "missing callback");
    fn(c, g_xbox_ram_host);
    save(c);
}

void x86_kernel(X86Context& c, uint8_t*, uint32_t ordinal) {
    static constexpr uint16_t slots[] = {
#include "ordinals.inc"
    };
    for (unsigned i = 0; i < sizeof(slots) / sizeof(*slots); ++i) {
        if (slots[i] != ordinal)
            continue;
        if (Host fn = recomp_lookup_kernel(0xfe000000u + 4 * i)) {
            host_call(c, fn);
            return;
        }
    }
    x86_trap(c, ordinal, "kernel ordinal missing");
}

void x86_icall(X86Context& c, uint8_t* base, uint32_t target) {
    c.last_icall = target;
    if (Host fn = recomp_lookup_manual(target))
        return host_call(c, fn);
    if (auto fn = find_guest(target))
        return fn(c, base);
    if (Host fn = recomp_lookup_kernel(target))
        return host_call(c, fn);
    save(c);
    static thread_local unsigned failures;
    if (failures < 16) {
        ++failures;
        recomp_icall_fail_log(target);
    }
    c.esp += 4;
    c.eax = 0;
}

void x86_resume(X86Context& c, uint8_t* base, const X86Resume& r) {
    c.esp = r.esp;
    x86_icall(c, base, r.target);
}

void x86_trap(X86Context& c, uint32_t pc, const char* why) {
    fprintf(stderr, "[XBE] %08x %s esp=%08x eax=%08x last=%08x\n", pc, why, c.esp, c.eax, c.last_icall);
    fflush(stderr);
    abort();
}
// INT 0x2D uses the platform guest mapping and the existing diagnostic stream.
void x86_debug_service(X86Context& c) {
    if (c.eax == 1) recomp_debug_service(c.eax, c.ecx);
    c.eax = 0;
}
void x86_priv(X86Context&, uint32_t, const char*) {
}
uint64_t x86_rdtsc() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return uint64_t(t.tv_sec) * 733333333 + uint64_t(t.tv_nsec) * 733333333 / 1000000000;
}
void x86_cpuid(X86Context& c) {
    if (!c.eax) {
        c.eax = 2;
        c.ebx = 0x756e6547;
        c.edx = 0x49656e69;
        c.ecx = 0x6c65746e;
    } else if (c.eax == 1) {
        c.eax = 0x68a;
        c.ebx = c.ecx = 0;
        c.edx = 0x0383f9ff;
    } else
        c.eax = c.ebx = c.ecx = c.edx = 0;
}
