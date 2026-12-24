#pragma once
// Included last by each generated file when SSX_WINDOW is set. Everything the
// SDK emits has `base` in scope, so its operands take the linear window. The
// helpers in memory.h and leaf.h are already parsed and keep the page map.
#include "memory.h"
#if !SSX_WINDOW
#error "window.h needs -DSSX_WINDOW=1"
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
#define X86_MEM8(a) (SsxRam<uint8_t>{base, uint32_t(a)})
#define X86_MEM16(a) (SsxRam<uint16_t>{base, uint32_t(a)})
#define X86_MEM32(a) (SsxRam<uint32_t>{base, uint32_t(a)})
#define X86_MEM64(a) (SsxRam<uint64_t>{base, uint32_t(a)})
#define X86_MEMF32(a) (SsxRam<float>{base, uint32_t(a)})
#define X86_MEMF64(a) (SsxRam<double>{base, uint32_t(a)})
#define X86_PTR(T, a) reinterpret_cast<T*>(ssx_vec(base, uint32_t(a)))
#define X86_LD128(a) x86_ld128(ssx_vec(base, uint32_t(a)))
#define X86_ST128(a, v) x86_st128(ssx_vec(base, uint32_t(a)), (v))
