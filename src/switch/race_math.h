#pragma once
#include <arm_neon.h>

/* Xbox x87 math uses either 24-bit precision or the recompiler's double
 * stack. Keep the sequence of products and sums in the original order,
 * including the stores that round intermediate results to float. */
static inline float64x2_t race_product(float32x2_t a, float32x2_t b)
{
    return vcvt_f64_f32(a) * vcvt_f64_f32(b);
}

static inline float64x2_t race_high_product(float32x4_t a, float32x4_t b)
{
    return vcvt_high_f64_f32(a) * vcvt_high_f64_f32(b);
}

static inline float32x4_t race_quat_mul(float32x4_t a, float32x4_t b, int wide)
{
    float32x4_t p = {a[0], a[1], a[0], -a[0]};
    float32x4_t q = {b[3], b[3], b[1], b[0]};
    float32x4_t r = {a[1], a[2], a[2], -a[1]};
    float32x4_t s = {b[2], b[0], b[3], b[1]};
    float32x4_t t = {a[2], a[0], a[1], a[2]};
    float32x4_t u = {b[1], b[2], b[0], b[2]};
    if (!wide)
        return ((b * a[3] + p * q) + r * s) - t * u;

    float64x2_t xy = vcvt_f64_f32(vget_low_f32(b)) * (double)a[3];
    float64x2_t zw = vcvt_high_f64_f32(b) * (double)a[3];
    xy += race_product(vget_low_f32(p), vget_low_f32(q));
    zw += race_high_product(p, q);
    xy += race_product(vget_low_f32(r), vget_low_f32(s));
    zw += race_high_product(r, s);
    xy -= race_product(vget_low_f32(t), vget_low_f32(u));
    zw -= race_high_product(t, u);
    return vcombine_f32(vcvt_f32_f64(xy), vcvt_f32_f64(zw));
}

static inline float32x4_t race_cross(float32x4_t a, float32x4_t b, int wide)
{
    float32x4_t ay = {a[1], a[2], a[0], 0};
    float32x4_t az = {a[2], a[0], a[1], 0};
    float32x4_t by = {b[1], b[2], b[0], 0};
    float32x4_t bz = {b[2], b[0], b[1], 0};
    if (!wide)
        return ay * bz - az * by;
    float64x2_t xy = race_product(vget_low_f32(ay), vget_low_f32(bz))
                   - race_product(vget_low_f32(az), vget_low_f32(by));
    float64x2_t z = race_high_product(ay, bz) - race_high_product(az, by);
    return vcombine_f32(vcvt_f32_f64(xy), vcvt_f32_f64(z));
}

static inline float32x4_t race_rotate(float32x4_t q, float32x4_t v, int wide)
{
    float32x4_t c = race_cross(q, v, wide);
    float32x4_t d = race_cross(q, c, wide);
    float32x4_t result = (c * (q[3] + q[3]) + v) + (d + d);
    return vsetq_lane_f32(0, result, 3);
}

static inline void race_basis(float *out, float32x4_t q, int wide)
{
    float32x4_t twice = q + q;
    float32x4_t xx = twice * q[0], yy = twice * q[1];
    float32x4_t zz = twice * q[2], w = twice * q[3];
    float d = 1.f - xx[0];
    float d0 = wide ? (float)((1.0 - yy[1]) - zz[2]) : (1.f - yy[1]) - zz[2];
    float32x4_t x = {d0, w[2] + xx[1], xx[2] - w[1], 0};
    float32x4_t y = {xx[1] - w[2], d - zz[2], w[0] + yy[2], 0};
    float32x4_t z = {w[1] + xx[2], yy[2] - w[0], d - yy[1], 0};
    vst1q_f32(out, x);
    vst1q_f32(out + 4, y);
    vst1q_f32(out + 8, z);
}

static inline float32x4_t race_transform(const float32x4_t *a, float32x4_t b)
{
    float32x4_t r = a[0] * b[0] + a[1] * b[1];
    return (r + a[2] * b[2]) + a[3] * b[3];
}

/* The caller checks that the two matrices do not overlap. */
static inline void race_model(float *out, const float *rhs, float32x4_t live[7])
{
    float32x4x4_t a = vld1q_f32_x4(out), b = vld1q_f32_x4(rhs);
    for (int i = 0; i < 2; ++i)
        vst1q_f32(out + i * 4, race_transform(a.val, b.val[i]));
    /* Leave the live partial sums in the guest SSE registers. */
    float32x4_t c = b.val[2], d = b.val[3];
    float32x4_t c2 = a.val[1] * c[1] + a.val[0] * c[0];
    float32x4_t c3 = a.val[2] * c[2] + c2;
    float32x4_t c4 = a.val[3] * c[3] + c3;
    float32x4_t d2 = a.val[1] * d[1] + a.val[0] * d[0];
    float32x4_t d3 = a.val[2] * d[2] + d2;
    float32x4_t d4 = a.val[3] * d[3] + d3;
    vst1q_f32(out + 8, c4);
    vst1q_f32(out + 12, d4);
    live[0] = vdupq_laneq_f32(d, 3);
    live[1] = d2;
    live[2] = d3;
    live[3] = d4;
    live[4] = vdupq_laneq_f32(d, 1);
    live[5] = vdupq_laneq_f32(c, 3);
    live[6] = c4;
}

static inline __attribute__((always_inline)) void race_mul_matrix(float *out, const float *pa, const float *pb)
{
    float32x4x4_t a = vld1q_f32_x4(pa), b = vld1q_f32_x4(pb);
    for (unsigned i = 0; i < 4; ++i)
        vst1q_f32(out + 4 * i, race_transform(a.val, b.val[i]));
}

/* Each SIMD lane holds the two clip bits for one axis. A failed low test
 * wins even with negative w. Reduce across axes only after all corners. */
static inline uint32x4_t race_clip(float32x4_t c)
{
    float32x4_t w = vdupq_laneq_f32(c, 3);
    return vbslq_u32(vcgeq_f32(c, -w), vcgeq_f32(c, w) & vdupq_n_u32(2), vdupq_n_u32(1));
}

static inline unsigned race_frustum(const float *a, const float *b, const float *m, uint32_t *last_high)
{
    float32x4x4_t rows = vld1q_f32_x4(m);
    float32x4_t x0 = rows.val[0] * a[0], x1 = rows.val[0] * b[0];
    float32x4_t y0 = rows.val[1] * a[1], y1 = rows.val[1] * b[1];
    float32x4_t z0 = rows.val[2] * a[2], z1 = rows.val[2] * b[2];
    float32x4_t w = rows.val[3];
    uint32x4_t all = {3, 3, 3, 0}, any = vdupq_n_u32(0);
#define RACE_CORNER(x,y,z) do {                       \
    uint32x4_t mask = race_clip(((x + y) + z) + w);   \
    all &= mask;                                      \
    any |= mask;                                      \
} while (0)
    RACE_CORNER(x0, y0, z0);
    RACE_CORNER(x0, y0, z1);
    RACE_CORNER(x0, z0, y1);
    RACE_CORNER(y0, z0, x1);
    RACE_CORNER(x1, y1, z1);
    RACE_CORNER(x1, y1, z0);
    RACE_CORNER(x1, z1, y0);
    float32x4_t last = ((y1 + z1) + x0) + w;
    uint32x4_t mask = race_clip(last);
    all &= mask;
    any |= mask;
    /* movmskps also keeps bit 3 for the comparison w <= w. */
    const uint32x4_t weights = {4, 8, 16, 0};
    *last_high = vaddvq_u32((mask & vdupq_n_u32(2)) * weights) | (last[3] == last[3] ? 64 : 0);
#undef RACE_CORNER
    return vmaxvq_u32(all) ? 1 : vmaxvq_u32(vsetq_lane_u32(0, any, 3)) ? 2 : 0;
}
