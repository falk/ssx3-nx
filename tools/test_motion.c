/* Host test: cc -std=c11 tools/test_motion.c -lm -o /tmp/test_motion && /tmp/test_motion
 * Compare the composed reprojection with separate camera transforms. */
#include "../src/deko/motion.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static const double W = 640, H = 480, Z = 16777215, NEAR = 20, FAR = 100000;

/* Column-major camera to (x w, y w, z w, w), with a yaw and an eye offset. */
static void camera(double m[16], double yaw, const double eye[3])
{
    double s = sin(yaw), c = cos(yaw), k = Z * FAR / (FAR - NEAR);
    double right[3] = {c, 0, -s}, up[3] = {0, 1, 0}, front[3] = {s, 0, c};
    memset(m, 0, 16 * sizeof *m);
    for (int i = 0; i < 3; i++) {
        double row[4] = {right[i] * 500 + front[i] * W / 2, -up[i] * 500 + front[i] * H / 2, front[i] * k, front[i]};
        for (int r = 0; r < 4; r++) {
            m[i * 4 + r] = row[r];
            m[12 + r] -= row[r] * eye[i];
        }
    }
    m[14] -= k * NEAR;
}

static void invert(const double m[16], double out[16])
{
    double a[4][8] = {0};
    for (int r = 0; r < 4; r++) {
        for (int k = 0; k < 4; k++) a[r][k] = m[k * 4 + r];
        a[r][4 + r] = 1;
    }
    for (int i = 0; i < 4; i++) {
        int pivot = i;
        for (int r = i + 1; r < 4; r++) if (fabs(a[r][i]) > fabs(a[pivot][i])) pivot = r;
        for (int k = 0; k < 8; k++) { double t = a[i][k]; a[i][k] = a[pivot][k]; a[pivot][k] = t; }
        double d = a[i][i];
        assert(d != 0);
        for (int k = 0; k < 8; k++) a[i][k] /= d;
        for (int r = 0; r < 4; r++) {
            double f = a[r][i];
            for (int k = 0; r != i && k < 8; k++) a[r][k] -= f * a[i][k];
        }
    }
    for (int r = 0; r < 4; r++) for (int k = 0; k < 4; k++) out[k * 4 + r] = a[r][4 + k];
}

int main(void)
{
    static const struct { double yaw, eye[3]; } moves[] = {
        {0, {0, 0, 0}}, {0.01, {0, 0, 0}}, {0, {5, -8, -60}}, {-0.02, {10, 4, -45}}};
    static const double scene[][2] = {{1280, 720}, {960, 540}};
    static const float depths[] = {0.2f, 0.9f, 0.99f, 0.999f, 0.99999f, 1};
    const float guest[3] = {W, H, Z};
    const double origin[3] = {0};
    double worst = 0;
    for (unsigned i = 0; i < sizeof moves / sizeof *moves; i++) {
        double now[16], prev[16], inverse[16];
        float inv_f[16], prev_f[16];
        camera(now, 0, origin);
        camera(prev, moves[i].yaw, moves[i].eye);
        invert(now, inverse);
        for (int r = 0; r < 4; r++) inverse[12 + r] += inverse[8 + r] * Z;
        for (int k = 0; k < 16; k++) { inv_f[k] = inverse[k]; prev_f[k] = prev[k]; }
        for (int size = 0; size < 2; size++) {
            float row[12];
            motion_reproject(row, inv_f, prev_f, guest, scene[size][0], scene[size][1]);
            for (int point = 0; point < 25 * 6; point++) {
                float x = (point % 5 + 0.5f) / 5 * scene[size][0], y = (point / 5 % 5 + 0.5f) / 5 * scene[size][1];
                float z = depths[point / 25] - 1, got[3];
                double q[4] = {x / scene[size][0] * W, y / scene[size][1] * H, z * Z, 1}, world[4] = {0}, old[4] = {0};
                for (int r = 0; r < 4; r++) for (int k = 0; k < 4; k++) world[r] += inverse[k * 4 + r] * q[k];
                for (int r = 0; r < 4; r++) for (int k = 0; k < 4; k++) old[r] += prev[k * 4 + r] * world[k];
                for (int r = 0; r < 3; r++)
                    got[r] = row[r * 4] * x + row[r * 4 + 1] * y + row[r * 4 + 2] * z + row[r * 4 + 3];
                assert((old[3] > 1e-6) == (got[2] > 1e-6f));
                if (old[3] <= 1e-6) continue;
                worst = fmax(worst, fabs(got[0] / got[2] - old[0] / old[3] / W) * scene[size][0]);
                worst = fmax(worst, fabs(got[1] / got[2] - old[1] / old[3] / H) * scene[size][1]);
            }
        }
    }
    printf("worst reprojection error %.5f scene pixels\n", worst);
    assert(worst < 0.05);
    return 0;
}
