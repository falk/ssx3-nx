#include "cpu/x86_ops.h"

// Work around GCC 16 passing an aligned(1) load to an ARM64 function.
#define x86_icall_fast(ctx, base, expr) do { \
    uint32_t target_value = (expr); \
    __asm__ ("" : "+r"(target_value)); \
    x86_icall_fast(ctx, base, target_value); \
} while (false)

static inline double ssx_fp_arg(double value) {
    __asm__ ("" : "+w"(value));
    return value;
}
