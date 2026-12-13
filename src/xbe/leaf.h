#pragma once
#include "memory.h"
#include "../switch/race_math.h"

// Mirror the non-calling paths of ssx3_overrides.c directly on the SDK
// context. No TLS register transfer, and no new context for a fallback.
// Only contiguous RAM is eligible. Keep MMIO and ring wraps in the C port.
static bool native_leaves;

static inline bool ssx_ram(uint32_t a, unsigned bytes) {
    return (a & 0x7fffffffu) <= 0x04000000u - bytes;
}

static inline float* ssx_floats(uint32_t a) {
    return reinterpret_cast<float*>(ssx_ptr(a));
}

// Share the packet builders with the C port. They validate the entire
// operation before writing and only need the volatile output registers.
extern "C" int ssx_bind_stream(uint32_t, uint32_t*, uint32_t*, uint32_t*);
extern "C" int ssx_index_packet(uint32_t, uint32_t*, uint32_t*, uint32_t*, void*);

template <uint32_t pc> static inline bool ssx_leaf(X86Context& c) {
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
    if constexpr (pc == 0x232fc0 || pc == 0x231470) {
        if (!native_leaves || c.df || !ssx_ram(c.esp, 16))
            return false;
        if constexpr (pc == 0x232fc0) {
            if (!ssx_bind_stream(c.esp, &c.eax, &c.ecx, &c.edx))
                return false;
        } else if (!ssx_index_packet(c.esp, &c.eax, &c.ecx, &c.edx, c.mm))
            return false;
        c.esp += 16;
        return true;
    }
    if constexpr (pc == 0x149a80 || pc == 0x1e7be0) {
        if (!native_leaves || !ssx_ram(c.esp, 16))
            return false;
        const uint32_t first = X86_MEM32(c.esp + 4);
        const uint32_t second = X86_MEM32(c.esp + 8);
        if constexpr (pc == 0x149a80) {
            if (!ssx_ram(c.ecx, 64) || !ssx_ram(second, 64) || !ssx_ram(first, 64))
                return false;
            race_mul_matrix(ssx_floats(first), ssx_floats(c.ecx), ssx_floats(second));
            c.eax = first;
            c.esp += 12;
        } else {
            const uint32_t matrix = X86_MEM32(c.esp + 12);
            if (!ssx_ram(first, 12) || !ssx_ram(second, 12) || !ssx_ram(matrix, 64))
                return false;
            c.eax = race_frustum(ssx_floats(first), ssx_floats(second), ssx_floats(matrix), &c.ecx);
            c.edx = ((c.esp - 4) & ~15u) - 0x20;
            c.esp += 16;
        }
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
    if constexpr (pc == 0x13b2e0) {
        if (!native_leaves || !ssx_ram(c.ecx, 16))
            return false;
        const float k = X86_MEMF32(0x2e0ffc);
        const float z = X86_MEMF32(0x2820b0);
        uint32_t color = 0;
        int64_t r = 0;
        for (unsigned i = 0; i != 4; ++i) {
            float x = float(double(X86_MEMF32(c.ecx + i * 4)) * double(k));
            // The final x87 comparison is against zero for negative
            // channels and against the scale for every other channel.
            const float limit = x < z ? z : k;
            c.fsw = x != x || limit != limit ? 0x4500 : x < limit ? 0x100 : x > limit ? 0 : 0x4000;
            x = x < z ? 0.0f : x > k ? 255.0f : x;
            r = x >= -0x1p63 && x < 0x1p63 ? int64_t(x) : INT64_MIN;
            color = (color << 8) | uint32_t(r);
        }
        c.eax = color;
        c.edx = uint32_t(uint64_t(r) >> 32);
        c.esp += 4;
        return true;
    }
    if constexpr (pc == 0x212388) {
        if (!native_leaves)
            return false;
        double v = c.st[c.top & 7];
        int64_t r = v >= -0x1p63 && v < 0x1p63 ? int64_t(v) : INT64_MIN;
        c.top = (c.top + 1) & 7;
        c.eax = uint32_t(r);
        c.edx = uint32_t(uint64_t(r) >> 32);
        c.esp += 4;
        return true;
    }
    return false;
}
