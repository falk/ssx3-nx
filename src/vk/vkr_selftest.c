/* Draws two overlapping triangles with depth and writes selftest.bmp.
 * Usage: vkr_selftest [out.bmp] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vkr.h"

#define W 640
#define H 480

static VkrVertex vtx(float x, float y, float z, float w, float r, float g, float b)
{
    VkrVertex v;
    memset(&v, 0, sizeof v);
    v.pos[0] = x; v.pos[1] = y; v.pos[2] = z; v.pos[3] = w;
    v.d0[0] = r; v.d0[1] = g; v.d0[2] = b; v.d0[3] = 1.0f;
    return v;
}

/* A strip followed by a list in the same pass must match two lists.
 * Use the GPU interpreter with MOV oPos,v0 and MUL oD0,v1,c[191]. */
static int test_strip(VkrContext *c)
{
    static const float in[][8] = {
        {100,100,0,1, 1,0,0,1}, {100,300,0,1, 1,0,0,1},
        {300,100,0,1, 1,0,0,1}, {300,300,0,1, 1,0,0,1},
        {400,100,0,1, 0,1,0,1}, {400,300,0,1, 0,1,0,1},
        {600,100,0,1, 0,1,0,1}, {600,300,0,1, 0,1,0,1}
    };
    static const uint32_t prog[] = {
        0x02F00001, 0, 0xE4002, 0, 0,0,0,0,
        0x06F00002, 3, 0xE4042, 0xBFE4003, 0,0,0,0
    };
    float constants[192][4] = {0};
    const uint32_t left[] = {0,1,2,1,2,3}, strip[] = {0,1,2,3};
    const uint32_t right[] = {4,5,6,5,6,7};
    const float black[4] = {0,0,0,1};
    static uint8_t frames[2][W * H * 4];
    VkrDrawState st = {0};
    st.write_mask = 15;
    st.keep_edges = 2;  /* Use the full target even in widescreen tests. */
    for (int i = 0; i < 2; ++i) {
        vkr_clear(c, black, 1, 1.0f);
        constants[191][0] = constants[191][3] = 1;
        constants[191][1] = 0;
        st.topology = i ? VKR_TOPO_STRIP : VKR_TOPO_TRIANGLES;
        if (!vkr_draw_vsh(c, in[0], 8, 2, prog, 2, 1, constants,
                          i ? strip : left, i ? 4 : 6, &st)) return 0;
        constants[191][1] = 1;
        st.topology = VKR_TOPO_TRIANGLES;
        if (!vkr_draw_vsh(c, in[0], 8, 2, prog, 2, 1, constants, right, 6, &st)) return 0;
        if (!vkr_read_back(c, frames[i])) return 0;
    }
    return frames[0][(250 * W + 250) * 4 + 2] == 255 &&
           frames[0][(250 * W + 550) * 4 + 1] == 255 &&
           !memcmp(frames[0], frames[1], sizeof frames[0]);
}

int main(int argc, char **argv)
{
    static uint8_t px[W * H * 4];
    const float clear[4] = {0.1f, 0.1f, 0.2f, 1.0f};
    /* Far triangle (z 0.8 of range) drawn last must lose to the near one. */
    const float zm = 16777215.0f;
    VkrVertex v[6] = {
        vtx(100, 80, 0.2f * zm, 1, 1, 0, 0), vtx(500, 120, 0.2f * zm, 1, 0, 1, 0),
        vtx(300, 420, 0.2f * zm, 1, 0, 0, 1),
        vtx(200, 60, 0.8f * zm, 1, 1, 1, 0), vtx(560, 300, 0.8f * zm, 1, 1, 1, 0),
        vtx(120, 440, 0.8f * zm, 1, 1, 1, 0),
    };
    const uint32_t idx[6] = {0, 1, 2, 3, 4, 5};
    VkrContext *c = vkr_create();
    FILE *f;
    uint8_t hdr[54] = {'B', 'M'};
    uint32_t sz = 54 + W * H * 4, off = 54, i;
    int y;

    if (!c) return 1;
    if (!vkr_set_target(c, W, H, zm)) return 1;
    vkr_clear(c, clear, 1, 1.0f);
    {
        VkrDrawState st;
        memset(&st, 0, sizeof st);
        st.keep_edges = 2;
        st.depth_test = st.depth_write = 1; st.depth_func = 0x203; st.write_mask = 0xF;

        vkr_draw(c, v, 6, idx, 6, &st);
    }
    if (!vkr_read_back(c, px)) return 1;

    memcpy(hdr + 2, &sz, 4); memcpy(hdr + 10, &off, 4);
    i = 40; memcpy(hdr + 14, &i, 4);
    i = W; memcpy(hdr + 18, &i, 4);
    i = (uint32_t)-H; memcpy(hdr + 22, &i, 4);          /* top-down */
    hdr[26] = 1; hdr[28] = 32;
    f = fopen(argc > 1 ? argv[1] : "selftest.bmp", "wb");
    if (!f) return 1;
    fwrite(hdr, 1, 54, f);
    for (y = 0; y < H; y++)
        fwrite(px + (size_t)y * W * 4, 1, W * 4, f);
    fclose(f);
    printf("pixel(300,200) = %02x%02x%02x (expect red-ish, near tri wins)\n",
           px[(200 * W + 300) * 4 + 2], px[(200 * W + 300) * 4 + 1], px[(200 * W + 300) * 4]);
    printf("pixel(520,290) = %02x%02x%02x (expect yellow, far tri only)\n",
           px[(290 * W + 520) * 4 + 2], px[(290 * W + 520) * 4 + 1], px[(290 * W + 520) * 4]);
    if (!test_strip(c)) {
        fprintf(stderr, "GPU vertex program strip/list test failed\n");
        vkr_destroy(c);
        return 1;
    }
    vkr_destroy(c);
    return 0;
}
