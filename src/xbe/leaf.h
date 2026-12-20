#pragma once
#include "memory.h"
#include "../switch/race_math.h"

// Mirror the non-calling paths of ssx3_overrides.c directly on the SDK
// context. No TLS register transfer, and no new context for a fallback.
// Only contiguous RAM is eligible. Keep MMIO and ring wraps in the C port.
inline bool native_leaves;

static inline bool ssx_ram(uint32_t a, unsigned bytes) {
    return (a & 0x7fffffffu) <= 0x04000000u - bytes;
}

static inline void ssx_upload_words(X86Context& c) {
    // The guest copies shader words to the constant cache and pushbuffer.
    // Keep x86 order for aliases, reverse copies and device addresses.
    const uint32_t src = c.esi & 0x7fffffff, dst = c.edi & 0x7fffffff;
    const uint32_t bytes = c.ecx * 4;
    if (!c.ecx || c.df || c.ecx > 1024 || !ssx_ram(c.esi, bytes) || !ssx_ram(c.edi, bytes) ||
        (src + bytes > dst && dst + bytes > src)) {
        ssx_rep<true>(c, 4);
        return;
    }
    memcpy(ssx_ptr(c.edi), ssx_ptr(c.esi), bytes);
    c.edi += bytes;
    c.esi += bytes;
    c.ecx = 0;
}

static inline float* ssx_floats(uint32_t a) {
    return reinterpret_cast<float*>(ssx_ptr(a));
}

// Share the packet builders with the C port. They validate the entire
// operation before writing and only need the volatile output registers.
extern "C" int ssx_attribute(uint32_t, uint32_t*, uint32_t*, uint32_t*);
extern "C" int ssx_bind_stream(uint32_t, uint32_t*, uint32_t*, uint32_t*);
extern "C" int ssx_stream_attributes(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t,
                                     int*, uint32_t*, uint32_t*);
extern "C" int ssx_index_packet(uint32_t, uint32_t*, uint32_t*, uint32_t*, void*);

// A null layout releases the current vertex streams without writing a
// packet. Validate all references before modifying any of them. The guest
// handles final releases, unusual layouts and pending scheduler yields.
static inline bool ssx_unbind_streams(X86Context& c) {
    const uint32_t dev = X86_MEM32(0x24b0d8);
    if (!ssx_ram(dev, 0xb28) || !c.host)
        return false;
    const uint32_t count = X86_MEM32(dev + 0xaf4);
    int& budget = *static_cast<int*>(c.host);
    if (count > 4 || budget < int(count))
        return false;
    uint32_t buffers[4];
    for (unsigned i = 0; i < count; ++i) {
        uint32_t buf = X86_MEM32(dev + 0xaf8 + i * 12);
        if (!buf || !ssx_ram(buf, 12) || !(uint32_t(X86_MEM32(buf)) & 0xffff))
            return false;
        buffers[i] = buf;
    }
    budget -= int(count);
    X86_MEM32(0x24ac38) = (uint32_t(X86_MEM32(0x24ac38)) & ~0x40000000u) | 0x70;
    for (unsigned i = 0; i < count; ++i) {
        uint32_t buf = buffers[i];
        X86_MEM32(buf + 8) = uint32_t(X86_MEM32(dev + 44));
        c.ecx = c.edx = uint32_t(X86_MEM32(buf)) - 0x80000;
        X86_MEM32(buf) = c.edx;
    }
    X86_MEM32(dev + 0xaf4) = 0;
    c.eax = count;
    c.esp += 16;
    return true;
}

// PAL DrawIndexedVertices has already flushed dirty state at 0023148D.
// Reuse the clean packet writer only if it won't need to rebind streams.
// A miss resumes the translation here, without repeating the state flush.
static inline bool ssx_submit_indices(X86Context& c, uint8_t* base) {
    const uint32_t sp = c.esp + 24; // saved EBP, two locals, EBX, ESI, EDI
    if (!native_leaves || c.df || sp < 24 || sp > 0x03fffff0 ||
        !ssx_ram(c.esi, 36) || uint32_t(X86_MEM32(0x24b0d8)) != c.esi)
        return false;
    const uint32_t state = X86_MEM32(0x24ac38);
    if ((state & 0x3fffffdf) || (!(state & 0x40000000) &&
        uint32_t(X86_MEM32(c.esi + 28)) != uint32_t(X86_MEM32(c.esi + 32))))
        return false;
    if (!ssx_index_packet(sp, &c.eax, &c.ecx, &c.edx, c.mm))
        return false;
    c.edi = ssx_stack_load(base, sp - 24);
    c.esi = ssx_stack_load(base, sp - 20);
    c.ebx = ssx_stack_load(base, sp - 16);
    c.ebp = ssx_stack_load(base, sp - 4);
    c.esp = sp + 16;
    return true;
}

// Direct calls keep the SDK's local GPRs and XMM vectors live. Only the
// x87 stack and status reside in the context. A miss changes no registers.
template <uint32_t pc>
static inline __attribute__((always_inline)) bool ssx_direct(
    X86Context& c, uint32_t& eax, uint32_t ecx, uint32_t& edx, uint32_t& esp) {
    if (!native_leaves)
        return false;
    if constexpr (pc == 0x149a80) {
        if (!ssx_ram(esp, 16))
            return false;
        // The entire argument range was checked above, including the
        // mapped stack case. Neither word can touch device memory.
        const auto args = reinterpret_cast<const volatile SsxWord<uint32_t>*>(ssx_ptr(esp + 4));
        const uint32_t dst = args[0].value;
        const uint32_t rhs = args[1].value;
        if (!ssx_ram(ecx, 64) || !ssx_ram(rhs, 64) || !ssx_ram(dst, 64))
            return false;
        race_mul_matrix(ssx_floats(dst), ssx_floats(ecx), ssx_floats(rhs));
        eax = dst;
        esp += 12;
        return true;
    }
    if constexpr (pc == 0x13b2e0) {
        if (!ssx_ram(ecx, 16) || float(X86_MEMF32(0x2e0ffc)) != 255.f ||
            float(X86_MEMF32(0x2820b0)) != 0.f)
            return false;
        // Two float factors have an exact double product. Round once,
        // then truncate and saturate all four unsigned channels together.
        float32x4_t scaled = vld1q_f32(ssx_floats(ecx)) * 255.f;
        uint32x4_t bytes = vminq_u32(vcvtq_u32_f32(scaled), vdupq_n_u32(255));
        const int32x4_t shifts = {24, 16, 8, 0};
        eax = vaddvq_u32(vshlq_u32(bytes, shifts));
        // Preserve the last channel's pre-clamp comparison and the
        // high word of the x87 indefinite integer on unordered input.
        float x = scaled[3];
        c.fsw = x != x ? 0x4500 : x < 255.f ? 0x100 : x > 255.f ? 0 : 0x4000;
        edx = x != x ? 0x80000000u : 0;
        esp += 4;
        return true;
    }
    if constexpr (pc == 0x212388) {
        double v = c.st[c.top & 7];
        int64_t r = v >= -0x1p63 && v < 0x1p63 ? int64_t(v) : INT64_MIN;
        c.top = (c.top + 1) & 7;
        eax = uint32_t(r);
        edx = uint32_t(uint64_t(r) >> 32);
        esp += 4;
        return true;
    }
    return false;
}

template <uint32_t pc> static inline bool ssx_leaf(X86Context& c) {
    if constexpr (pc == 0x149a80 || pc == 0x13b2e0 || pc == 0x212388)
        return ssx_direct<pc>(c, c.eax, c.ecx, c.edx, c.esp);
    if constexpr (pc == 0x5a5b0) {
        if (!native_leaves || !ssx_ram(c.esp, 8) || !ssx_ram(c.ecx, 64))
            return false;
        uint32_t rhs = X86_MEM32(c.esp + 4);
        if (!ssx_ram(rhs, 64) || (c.ecx + 64 > rhs && rhs + 64 > c.ecx))
            return false;
        float32x4_t live[7];
        race_model(ssx_floats(c.ecx), ssx_floats(rhs), live);
        memcpy(c.xmm, live, sizeof live);
        c.st[(c.top + 7) & 7] = live[0][0];
        c.eax = rhs;
        c.esp += 8;
        return true;
    }
    if constexpr (pc == 0x1d720 || pc == 0x1d9d0 || pc == 0x1e4b0) {
        constexpr bool basis = pc == 0x1e4b0;
        if (!native_leaves || !ssx_ram(c.esp, basis ? 8 : 12) || !ssx_ram(c.ecx, basis ? 32 : 16))
            return false;
        uint32_t dst = X86_MEM32(c.esp + 4);
        if (!ssx_ram(dst, basis ? 64 : 16))
            return false;
        float* out = ssx_floats(dst);
        const float* src = ssx_floats(c.ecx);
        int wide = c.fcw & 0x300u;
        if constexpr (basis) {
            float32x4_t q = vld1q_f32(src + 4);
            race_basis(out, q, wide);
            X86_MEMF32(c.esp + 4) = 1.f - (q[0] + q[0]) * q[0];
            out[12] = src[0];
            out[13] = src[1];
            memcpy(&c.edx, out + 13, 4);
            out[14] = src[2];
            memcpy(&c.ecx, out + 14, 4);
            out[15] = 1.f;
        } else {
            uint32_t arg = X86_MEM32(c.esp + 8);
            if (!ssx_ram(arg, pc == 0x1d720 ? 16 : 12))
                return false;
            const float* rhs = ssx_floats(arg);
            if constexpr (pc == 0x1d720) {
                vst1q_f32(out, race_quat_mul(vld1q_f32(src), vld1q_f32(rhs), wide));
                memcpy(&c.edx, out + 3, 4);
                c.ecx = dst;
            } else {
                float32x4_t v = {rhs[0], rhs[1], rhs[2], 0};
                float32x4_t rot = race_rotate(vld1q_f32(src), v, wide);
                vst1q_f32(c.xmm[0].f, rot);
                vst1q_f32(out, rot);
            }
        }
        c.eax = dst;
        c.esp += basis ? 8 : 12;
        return true;
    }
    if constexpr (pc == 0x2317b0) {
        if (!native_leaves || !ssx_attribute(c.esp, &c.eax, &c.ecx, &c.edx))
            return false;
        c.esp += 24;
        return true;
    }
    if constexpr (pc == 0x232fc0 || pc == 0x231470) {
        if (!native_leaves || c.df || !ssx_ram(c.esp, 16))
            return false;
        if constexpr (pc == 0x232fc0) {
            if (!uint32_t(X86_MEM32(c.esp + 4)))
                return ssx_unbind_streams(c);
            if (!ssx_bind_stream(c.esp, &c.eax, &c.ecx, &c.edx))
                return false;
        } else if (!ssx_index_packet(c.esp, &c.eax, &c.ecx, &c.edx, c.mm))
            return false;
        c.esp += 16;
        return true;
    }
    if constexpr (pc == 0x1e7be0) {
        if (!native_leaves || !ssx_ram(c.esp, 16))
            return false;
        const uint32_t first = X86_MEM32(c.esp + 4);
        const uint32_t second = X86_MEM32(c.esp + 8);
        const uint32_t matrix = X86_MEM32(c.esp + 12);
        if (!ssx_ram(first, 12) || !ssx_ram(second, 12) || !ssx_ram(matrix, 64))
            return false;
        c.eax = race_frustum(ssx_floats(first), ssx_floats(second), ssx_floats(matrix), &c.ecx);
        c.edx = ((c.esp - 4) & ~15u) - 0x20;
        c.esp += 16;
        return true;
    }
    if constexpr (pc == 0x232150 || pc == 0x2320a0) {
        constexpr unsigned rows = pc == 0x232150 ? 4 : 1;
        constexpr unsigned bytes = rows * 16;
        if (!native_leaves || c.ecx > 256 - rows || !ssx_ram(c.edx, bytes))
            return false;
        const uint32_t put = X86_MEM32(0x24b0e0);
        const uint32_t end = put + 12 + bytes;
        if (!ssx_ram(put, 12 + bytes) || end >= uint32_t(X86_MEM32(0x24b0e4)))
            return false;
        auto cmd = reinterpret_cast<uint32_t*>(ssx_ptr(put));
        X86_MEM32(0x24b0e0) = end;
        uint32_t data[rows * 4];
        if constexpr (rows == 4)
            memcpy(data, ssx_ptr(c.edx), bytes);
        cmd[0] = 0x41ea4;
        cmd[1] = c.ecx;
        cmd[2] = rows == 4 ? 0x400b80 : 0x100b80;
        c.ecx = 0x24a020 + c.ecx * 16;
        if constexpr (rows == 1)
            memcpy(data, ssx_ptr(c.edx), bytes);
        memcpy(cmd + 3, data, bytes);
        memcpy(ssx_ptr(c.ecx), data, bytes);
        if constexpr (rows == 4)
            memcpy(c.mm, data, bytes);
        c.eax = end;
        c.esp += 4;
        return true;
    }
    return false;
}
