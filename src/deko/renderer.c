/* Native Switch implementation of the NV2A backend's vkr.h interface.
 * Frames own their command and upload memory until the queue fence passes.
 * The main target stays on the GPU, including the final gamma/HUD pass. */
#include <switch.h>
#include <arm_neon.h>
#include <deko3d.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "vkr.h"
#include "combiner.h"
#include "vsh_range.h"

typedef struct {
    uint32_t hash, kind, words;
    const uint32_t *key;
    const unsigned char *data;
    size_t bytes;
    const uint8_t *const_slots;
    unsigned slot_count;
} Preset;
#include "shaders.h"
#include "graphics.h"
#include "resolution.h"
#include "pacing.h"
#include "motion.h"
extern int64_t nx_present_clock_ns(void);
extern int ssx3_InGame(void);
extern int ssx3_InGameMenuUp(void);
extern int ssx3_SplitScreen(void);
#include "smaa/AreaTex.h"
#include "smaa/SearchTex.h"

extern int xbox_FramebufferHandOver(void);
extern void xbox_FramebufferTakeBack(void);
extern unsigned xbox_FramebufferOverlayPixels(uint32_t *, int, int);
extern unsigned xbox_FramebufferGammaTexels(uint32_t *);
extern const uint8_t *xbox_FramebufferGammaLut(void);

enum {
    W = 1280,
    H = 720,
    FRAMES = 3,
    CMD = 8 << 20,
    UP = 64 << 20,
    TEX = 256 << 20,
    NIMAGE = 8192,
    NSAMP = 128,
    NRT = 32,
    DEPTH = 4 + NRT,
    TEMP,
    AO,
    EDGES,
    WEIGHTS,
    AREA,
    SEARCH,
    MENU,
    RIDERS,
    OPAQUE,
    REDUCED,
    FIRST_TEXTURE = REDUCED + 8 * (SCALE_COUNT - 1),
    OVW = 640,
    OVH = 80
};
#define CPU (DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached)
#define GPU (DkMemBlockFlags_Image | DkMemBlockFlags_GpuCached)

struct VkrTex {
    DkImage image;
    uint64_t key;
    unsigned w, h, id, levels;
    VkrTex *next;
};
typedef struct {
    VkrTex color, depth;
    unsigned w, h;
    float z, inv_w, inv_h, inv_z, scale;
} Target;
/* xbox.frag reads only this suffix of binding 1. The vertex offsets
 * change on every draw, but the fragment parameters usually don't. */
typedef struct {
    uint32_t alpha, ref;
    float w_scale;
    uint32_t sprite, tag;
} FragmentPush;
typedef struct {
    DkMemBlock data;
    DkFence fence;
    bool pending, measured;
    unsigned level;
} Frame;
/* Only the fixed-function fields participate in a pipeline bind.
 * Keep the two spans separate from uniforms and texture pointers. */
enum {
    COLOR_DEPTH_BYTES = offsetof(VkrDrawState, alpha_func),
    STENCIL_BYTES = offsetof(VkrDrawState, rider) - offsetof(VkrDrawState, stencil_test)
};
/* Own the data until submission. The executor reuses its vertex and index
 * arrays as soon as the callback returns. */
typedef struct {
    VkrDrawState state;
    unsigned count, bytes, vertices, stride, raw_slots;
    bool restart;
    uint16_t indices[2048];
    _Alignas(16) uint8_t data[32768];
} DrawBatch;

static void flush_batch(VkrContext *c);

typedef struct {
    VkrTex color, depth, temp, ao, edges, weights, riders, opaque;
} SceneImages;

struct VkrContext {
    DrawBatch batch;
    unsigned merged, merged_frame;
    bool batching, batch_raw;
    DkDevice dev;
    DkQueue queue;
    DkCmdBuf cmd;
    DkSwapchain swap;
    DkMemBlock code, images, desc, textures;
    unsigned code_pos, image_pos, tex_pos, count, serial, used, frame;
    Frame frames[FRAMES];
    DkShader vs, vsh, fs, fw, screen, present;
    DkShader occlusion, composite, edges, weights, blend, sharpen, menu_present;
    VkrTex temp, ao, edge_map, weight_map, area, search, menu;
    Graphics graphics;
    DkShader motion, motion_low, easu, upscale;
    SceneImages reduced[SCALE_COUNT - 1];
    VkrTex riders, opaque;
    Resolution resolution;
    unsigned level, shadow_base, soft_draws, tagged, player_tags;
    bool world, tags, has_rider, depth_ready, depth_dirty, measured;
    unsigned soft_depth; /* image bound for soft particles, 0 = none */
    VkrScene scene;
    unsigned menu_serial, post_frames;

    bool camera, tables;
    Target main, shadows[NRT], *rt;
    VkrTex display[FRAMES], white, ramp, overlay;
    VkrTex tex[NIMAGE], *hash[NIMAGE];
    unsigned nrt;
    bool recording, hold, purge, dirty, descriptor_dirty, pillar;
    float squeeze;
    DkShader variants[PRESET_COUNT + 1];
    const DkShader *bound_vs, *bound_fs, *program;
    bool log_shaders;
    uint32_t seen[512], num_seen;
    unsigned draws, kick_draws, next_kick;
    unsigned prog_off, prog_hash, prog_len, const_off, overlay_serial, gamma_serial;
    unsigned const_first, const_count;
    const uint8_t *const_slots;
    float constants[192][4];
    VkrUniforms uniforms;
    unsigned rc_off;
    DkResHandle handles[4];
    FragmentPush fragment_push;
    unsigned index_size;
    DkScissor guest_scissor;
    bool scissor_valid, pipeline_valid, mask_write;
    uint8_t color_depth[COLOR_DEPTH_BYTES], stencil[STENCIL_BYTES];
    uint32_t last_alpha, last_variant;
    int last_w;
    bool white_ready;
    bool stats, trace_pacing;
    uint64_t last_present;
    int64_t deadline, pace_budget;
    uint64_t pace_ns;
    unsigned intervals[60], incoming[60], interval_count;
    unsigned stat_frames, fallback_vs, fallback_fs, batches;
    uint64_t fence_ticks, acquire_ticks, submit_ticks, last_stats;
    uint64_t gpu_ns, gpu_max_ns;
    unsigned gpu_samples;
    unsigned raw_draws, raw_fail, raw_max;
    uint64_t raw_bytes;
    uint8_t *cpu;
    DkGpuAddr gpu;
};

static unsigned align_up(unsigned n, unsigned a) { return (n + a - 1) & ~(a - 1); }
static DkMemBlock block(VkrContext *c, unsigned size, unsigned flags)
{
    DkMemBlockMaker m;
    dkMemBlockMakerDefaults(&m, c->dev, align_up(size, 4096));
    m.flags = flags;
    return dkMemBlockCreate(&m);
}

static bool load(VkrContext *c, DkShader *out, const unsigned char *data, size_t size)
{
    uint32_t h[4];
    memcpy(h, data, sizeof h);
    unsigned at = align_up(c->code_pos, DK_SHADER_CODE_ALIGNMENT);
    if (memcmp(data, "DKSH", 4) || (uint64_t)h[2] + h[3] > size ||
        at + h[3] + DK_SHADER_CODE_UNUSABLE_SIZE > dkMemBlockGetSize(c->code))
        return false;
    memcpy((uint8_t *)dkMemBlockGetCpuAddr(c->code) + at, data + h[2], h[3]);
    DkShaderMaker m;
    dkShaderMakerDefaults(&m, c->code, at);
    m.control = data;
    dkShaderInitialize(out, &m);
    c->code_pos = at + h[3];
    return dkShaderIsValid(out);
}

static bool image_levels(VkrContext *c, VkrTex *t, unsigned w, unsigned h, DkImageFormat fmt, unsigned flags,
                         unsigned id, bool cache, unsigned levels)
{
    DkImageLayoutMaker m;
    dkImageLayoutMakerDefaults(&m, c->dev);
    m.format = fmt;
    m.mipLevels = t->levels = levels;
    m.flags = flags;
    m.dimensions[0] = w;
    m.dimensions[1] = h;
    if (fmt == DkImageFormat_RGBA_BC1 || fmt == DkImageFormat_RGBA_BC2 || fmt == DkImageFormat_RGBA_BC3) {
        unsigned rows = (h + 31) / 32, tile = DkTileSize_SixteenGobs;
        while (tile && (1u << (tile - 1)) >= rows)
            tile--;
        m.flags |= DkImageFlags_CustomTileSize;
        m.tileSize = tile;
    }
    DkImageLayout layout;
    dkImageLayoutInitialize(&layout, &m);
    DkMemBlock mem = cache ? c->textures : c->images;
    unsigned *cursor = cache ? &c->tex_pos : &c->image_pos;
    unsigned off = align_up(*cursor, dkImageLayoutGetAlignment(&layout));
    uint64_t end = off + dkImageLayoutGetSize(&layout);
    if (end > dkMemBlockGetSize(mem))
        return false;
    *cursor = end;
    dkImageInitialize(&t->image, &layout, mem, off);
    t->w = w;
    t->h = h;
    t->id = id;
    if (id < NIMAGE) {
        DkImageView view;
        dkImageViewDefaults(&view, &t->image);
        DkImageDescriptor *table = dkMemBlockGetCpuAddr(c->desc);
        dkImageDescriptorInitialize(table + id, &view, false, false);
        c->descriptor_dirty = true;
    }
    return true;
}

static bool image(VkrContext *c, VkrTex *t, unsigned w, unsigned h, DkImageFormat fmt, unsigned flags,
                  unsigned id, bool cache)
{
    return image_levels(c, t, w, h, fmt, flags, id, cache, 1);
}

// Compress the scene color pair and scene depth, which every world draw
// tests. Keep the display, depth snapshots and recycled shadow heap separate.
#define SCENE_FLAGS (DkImageFlags_UsageRender | DkImageFlags_HwCompression)

static bool target(VkrContext *c, Target *t, unsigned w, unsigned h, unsigned id)
{
    unsigned flags = id ? DkImageFlags_UsageRender : SCENE_FLAGS;
    return image(c, &t->color, w, h, DkImageFormat_RGBA8_Unorm, flags, id, false) &&
           image(c, &t->depth, w, h, DkImageFormat_Z24S8, flags, id == 0 ? DEPTH : NIMAGE, false);
}

static void bind_target(VkrContext *c, Target *t)
{
    DkImageView color, depth;
    dkImageViewDefaults(&color, &t->color.image);
    dkImageViewDefaults(&depth, &t->depth.image);
    if (t == &c->main && c->tags) {
        DkImageView riders;
        dkImageViewDefaults(&riders, &c->riders.image);
        const DkImageView *views[] = {&color, &riders};
        dkCmdBufBindRenderTargets(c->cmd, views, 2, &depth);
    } else
        dkCmdBufBindRenderTarget(c->cmd, &color, &depth);
    DkViewport vp = {0, 0, t->color.w, t->color.h, 0, 1};
    dkCmdBufSetViewports(c->cmd, 0, &vp, 1);
    c->rt = t;
    c->scissor_valid = false;
}

// Exchange images, never descriptors. Already submitted frames keep their
// own handles. Return to the native set before recording any HUD draws.
static void swap_resolution(VkrContext *c, unsigned level)
{
    SceneImages *r = &c->reduced[level - 1];
    SceneImages old = {c->main.color, c->main.depth, c->temp,   c->ao,
                       c->edge_map,   c->weight_map, c->riders, c->opaque};
    c->main.color = r->color;
    c->main.depth = r->depth;
    c->temp = r->temp;
    c->ao = r->ao;
    c->edge_map = r->edges;
    c->weight_map = r->weights;
    c->riders = r->riders;
    c->opaque = r->opaque;
    *r = old;
    c->main.scale = (float)c->main.color.h / c->main.h;
    c->scissor_valid = false;
}

static void begin(VkrContext *c)
{
    if (c->recording)
        return;
    Frame *f = &c->frames[c->frame];
    if (f->pending) {
        uint64_t start = c->stats ? armGetSystemTick() : 0;
        if (dkFenceWait(&f->fence, -1) != DkResult_Success) {
            fprintf(stderr, "[DEKO] frame fence failed, queue error %d\n", dkQueueIsInErrorState(c->queue));
            abort();
        }
        if (c->stats)
            c->fence_ticks += armGetSystemTick() - start;
    }
    dkCmdBufClear(c->cmd);
    dkCmdBufAddMemory(c->cmd, f->data, 0, CMD);
    c->cpu = (uint8_t *)dkMemBlockGetCpuAddr(f->data) + CMD;
    c->gpu = dkMemBlockGetGpuAddr(f->data) + CMD;
    // Leave room to rebase the first partial constant upload to c[0].
    c->used = sizeof c->constants;
    c->world = (c->graphics.dynamic || c->graphics.fsr || c->graphics.blur || c->graphics.soft) &&
               ssx3_InGame() && !ssx3_SplitScreen() && !ssx3_InGameMenuUp();
    c->measured = c->stats || (c->world && c->graphics.dynamic);
    if (c->measured) {
        /* Two 16-byte reports before the constant padding. Read the previous
         * use of this frame only after its fence, with no extra GPU wait. */
        if (f->pending && f->measured) {
            const volatile uint64_t *reports = (const volatile uint64_t *)c->cpu;
            uint64_t start = reports[1], end = reports[3];
            if (start && end >= start) {
                uint64_t ns = dkTimestampToNs(end - start);
                if (c->world && c->graphics.dynamic) {
                    unsigned before = c->resolution.level;
                    resolution_sample(&c->resolution, f->level, ns);
                    if (before != c->resolution.level && c->stats)
                        fprintf(stderr, "[GRAPHICS] dynamic %up GPU %.2f ms\n",
                                scene_height[c->resolution.level], ns / 1e6);
                }
                c->gpu_ns += ns;
                if (ns > c->gpu_max_ns)
                    c->gpu_max_ns = ns;
                c->gpu_samples++;
            }
        }
        c->used += 32;
        dkCmdBufReportCounter(c->cmd, DkCounter_Timestamp, c->gpu);
    }
    if (!c->world || !c->graphics.dynamic)
        c->resolution = (Resolution){0};
    c->level = !c->world ? 0 : c->graphics.dynamic ? c->resolution.level : c->graphics.fsr ? 2 : 0;
    f->measured = c->measured;
    f->level = c->level;
    c->tags = c->world && c->graphics.blur;
    c->has_rider = false;
    c->depth_ready = false;
    c->depth_dirty = true;
    c->soft_depth = 0;
    if (c->level)
        swap_resolution(c, c->level);
    c->rc_off = UINT32_MAX;
    c->pipeline_valid = false;
    c->prog_len = 0;
    c->const_off = UINT32_MAX;
    c->bound_vs = c->bound_fs = NULL;
    c->recording = true;
    DkGpuAddr desc = dkMemBlockGetGpuAddr(c->desc);
    dkCmdBufBindImageDescriptorSet(c->cmd, desc, NIMAGE);
    dkCmdBufBindSamplerDescriptorSet(c->cmd, desc + NIMAGE * sizeof(DkImageDescriptor), NSAMP);
    dkCmdBufBindStorageBuffer(c->cmd, DkStage_Vertex, 5, c->gpu, UP);
    DkRasterizerState rs;
    dkRasterizerStateDefaults(&rs);
    rs.cullMode = DkFace_None;
    dkCmdBufBindRasterizerState(c->cmd, &rs);
    bind_target(c, &c->main);
    if (c->tags) {
        DkScissor full = {0, 0, c->riders.w, c->riders.h};
        dkCmdBufSetScissors(c->cmd, 0, &full, 1);
        const float zero[4] = {0};
        dkCmdBufClearColor(c->cmd, 1, DkColorMask_R, zero);
    }
}

static unsigned reserve(VkrContext *c, unsigned bytes, unsigned alignment)
{
    unsigned off = align_up(c->used, alignment);
    if (bytes > UP - off)
        return UINT32_MAX;
    c->used = off + bytes;
    return off;
}

/* Send the commands recorded so far to the GPU. Bound state persists
 * across command lists on the queue, so the caches above stay valid. */
static void kick(VkrContext *c)
{
    dkQueueSubmitCommands(c->queue, dkCmdBufFinishList(c->cmd));
    dkQueueFlush(c->queue);
}

/* Sequential writes into uncached command-buffer memory. Each byte
 * is written once. The general memcpy uses overlapping tail stores
 * and scalar register pairs on this toolchain. */
static inline void stream_upload(uint8_t *restrict dst, const void *src, size_t bytes)
{
    const uint8_t *p = src;
    while (bytes >= 64) {
        uint8x16x4_t v = vld1q_u8_x4(p);
        vst1q_u8_x4(dst, v);
        dst += 64;
        p += 64;
        bytes -= 64;
    }
    while (bytes >= 16) {
        vst1q_u8(dst, vld1q_u8(p));
        dst += 16;
        p += 16;
        bytes -= 16;
    }
    if (bytes) memcpy(dst, p, bytes);
}

static bool upload(VkrContext *c, VkrTex *t, const void *data, unsigned bytes)
{
    begin(c);
    flush_batch(c);
    unsigned off = reserve(c, bytes, 256);
    if (off == UINT32_MAX)
        return false;
    stream_upload(c->cpu + off, data, bytes);
    DkImageView view;
    dkImageViewDefaults(&view, &t->image);
    DkImageRect r = {0, 0, 0, t->w, t->h, 1};
    DkCopyBuf src = {c->gpu + off, 0, 0};
    dkCmdBufCopyBufferToImage(c->cmd, &src, &view, &r, 0);
    c->dirty = true;
    return true;
}

// A graphics pass reading the previous render target needs fragment
// ordering. Only outstanding copy commands require a full barrier.
static void visible(VkrContext *c, DkBarrier order)
{
    if (order != DkBarrier_None || c->dirty || c->descriptor_dirty) {
        dkCmdBufBarrier(c->cmd, c->dirty ? DkBarrier_Full : order,
                        DkInvalidateFlags_Image | (c->descriptor_dirty ? DkInvalidateFlags_Descriptors : 0));
        c->dirty = c->descriptor_dirty = false;
    }
}

VkrContext *vkr_create(void)
{
    VkrContext *c = calloc(1, sizeof *c);
    if (!c)
        return NULL;
    DkDeviceMaker dm;
    dkDeviceMakerDefaults(&dm);
    if (!(c->dev = dkDeviceCreate(&dm)))
        goto fail;
    DkQueueMaker qm;
    dkQueueMakerDefaults(&qm, c->dev);
    if (!(c->queue = dkQueueCreate(&qm)))
        goto fail;
    DkCmdBufMaker cm;
    dkCmdBufMakerDefaults(&cm, c->dev);
    if (!(c->cmd = dkCmdBufCreate(&cm)))
        goto fail;
    unsigned code_bytes = 1 << 20;
    for (unsigned i = 0; i < PRESET_COUNT; i++)
        code_bytes += presets[i].bytes;
    c->code = block(c, code_bytes, CPU | DkMemBlockFlags_Code);
    c->images = block(c, 160 << 20, GPU);
    c->textures = block(c, TEX, GPU);
    c->desc = block(c, NIMAGE * sizeof(DkImageDescriptor) + NSAMP * sizeof(DkSamplerDescriptor), CPU);
    if (!c->code || !c->images || !c->textures || !c->desc)
        goto fail;
#define LOAD(dst, src)                                                                                       \
    if (!load(c, &c->dst, src, sizeof src))                                                                  \
    goto fail
    LOAD(vs, xbox_vert);
    LOAD(vsh, xbox_vsh_vert);
    LOAD(fs, xbox_frag);
    LOAD(fw, xbox_w_depth_frag);
    LOAD(screen, crt_vert);
    LOAD(present, present_frag);
    LOAD(menu_present, present_graphics_menu_frag);
    LOAD(motion, post_motion_frag);
    LOAD(motion_low, post_motion_low_frag);
    LOAD(easu, post_easu_frag);
    LOAD(upscale, post_upscale_frag);
    LOAD(occlusion, post_occlusion_frag);
    LOAD(composite, post_composite_frag);
    LOAD(edges, post_smaa_edges_frag);
    LOAD(weights, post_smaa_weights_frag);
    LOAD(blend, post_smaa_blend_frag);
    LOAD(sharpen, post_sharpen_frag);
#undef LOAD
    for (unsigned i = 0; i < PRESET_COUNT; i++)
        if (!load(c, &c->variants[i], presets[i].data, presets[i].bytes))
            goto fail;
    const char *trace = getenv("SSX3NX_LOG_SHADERS");
    c->log_shaders = trace && atoi(trace);
    DkSamplerDescriptor *sd =
        (void *)((uint8_t *)dkMemBlockGetCpuAddr(c->desc) + NIMAGE * sizeof(DkImageDescriptor));
    for (unsigned i = 0; i < 96; i++) {
        DkSampler s;
        dkSamplerDefaults(&s);
        s.wrapMode[0] = i & 3;
        s.wrapMode[1] = (i >> 2) & 3;
        s.minFilter = s.magFilter = i >= 16 ? DkFilter_Linear : DkFilter_Nearest;
        // Samplers 0..15 are point, 16..31 bilinear, then four banks
        // of trilinear and 2x/4x/8x AF with the same wrap modes.
        if (i >= 32) {
            s.mipFilter = DkMipFilter_Linear;
            s.maxAnisotropy = 1u << (i / 16 - 2);
        }
        dkSamplerDescriptorInitialize(sd + i, &s);
    }
    for (unsigned i = 0; i < FRAMES; i++) {
        if (!(c->frames[i].data = block(c, CMD + UP, CPU)))
            goto fail;
        if (!image(c, &c->display[i], W, H, DkImageFormat_RGBA8_Unorm,
                   DkImageFlags_UsageRender | DkImageFlags_UsagePresent, NIMAGE, false))
            goto fail;
    }
    if (!target(c, &c->main, W, H, 0) || !image(c, &c->white, 1, 1, DkImageFormat_RGBA8_Unorm, 0, 1, false) ||
        !image(c, &c->ramp, 256, 1, DkImageFormat_RGBA8_Unorm, 0, 2, false) ||
        !image(c, &c->overlay, OVW, OVH, DkImageFormat_RGBA8_Unorm, 0, 3, false))
        goto fail;
    const char *batch = getenv("SSX3NX_BATCH");
    c->batching = !batch || atoi(batch);
    c->batch_raw = !batch || atoi(batch) != 2;
    unsigned render = DkImageFlags_UsageRender;
    if (!image(c, &c->temp, W, H, DkImageFormat_RGBA8_Unorm, SCENE_FLAGS, TEMP, false) ||
        !image(c, &c->ao, W / 2, H / 2, DkImageFormat_R8_Unorm, render, AO, false) ||
        !image(c, &c->edge_map, W, H, DkImageFormat_RG8_Unorm, render, EDGES, false) ||
        !image(c, &c->weight_map, W, H, DkImageFormat_RGBA8_Unorm, render, WEIGHTS, false) ||
        !image(c, &c->area, AREATEX_WIDTH, AREATEX_HEIGHT, DkImageFormat_RG8_Unorm, 0, AREA, false) ||
        !image(c, &c->search, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, DkImageFormat_R8_Unorm, 0, SEARCH, false) ||
        !image(c, &c->menu, MENU_W, MENU_H, DkImageFormat_RGBA8_Unorm, 0, MENU, false))
        goto fail;
    if (!image(c, &c->riders, W, H, DkImageFormat_R8_Unorm, render, RIDERS, false) ||
        !image(c, &c->opaque, W, H, DkImageFormat_Z24S8, render, OPAQUE, false))
        goto fail;
    for (unsigned i = 1; i < SCALE_COUNT; i++) {
        unsigned h = scene_height[i], w = h * 16 / 9, id = REDUCED + 8 * (i - 1);
        SceneImages *r = &c->reduced[i - 1];
        if (!image(c, &r->color, w, h, DkImageFormat_RGBA8_Unorm, SCENE_FLAGS, id, false) ||
            !image(c, &r->depth, w, h, DkImageFormat_Z24S8, SCENE_FLAGS, id + 1, false) ||
            !image(c, &r->temp, w, h, DkImageFormat_RGBA8_Unorm, SCENE_FLAGS, id + 2, false) ||
            !image(c, &r->ao, w / 2, h / 2, DkImageFormat_R8_Unorm, render, id + 3, false) ||
            !image(c, &r->edges, w, h, DkImageFormat_RG8_Unorm, render, id + 4, false) ||
            !image(c, &r->weights, w, h, DkImageFormat_RGBA8_Unorm, render, id + 5, false) ||
            !image(c, &r->riders, w, h, DkImageFormat_R8_Unorm, render, id + 6, false) ||
            !image(c, &r->opaque, w, h, DkImageFormat_Z24S8, render, id + 7, false))
            goto fail;
    }
    c->shadow_base = c->image_pos;
    graphics_init();
    c->graphics = graphics_current();
    c->serial = 1;
    const char *stats = getenv("RECOMP_VKR_STATS");
    c->stats = stats && atoi(stats);
    const char *pace = getenv("SSX3NX_PACING_STATS");
    c->trace_pacing = pace && atoi(pace);
    const char *limit = getenv("SSX3NX_PRESENT_US");
    const char *mode = getenv("RECOMP_FPS30");
    const char *flip = getenv("RECOMP_FLIP_HZ");
    int us = limit ? atoi(limit) : PRESENT_LIMIT_US;
    if (us > 0 && (!mode || !atoi(mode)) && (!flip || !atoi(flip)) && !getenv("RECOMP_VBLANK_HZ"))
        c->pace_budget = (us > PRESENT_LIMIT_US ? PRESENT_LIMIT_US : us) * 1000;
    fprintf(stderr, "[DEKO] early present budget %lld us\n", (long long)c->pace_budget / 1000);
    /* SSX3NX_DEKO_KICK=N: also submit every N draws, so the GPU starts on a
     * frame while the executor still records it. Off by default: in races
     * the extra submissions cost the game thread ~1 ms a frame (p90 update +
     * render 15.0 -> 18.0 ms) and the GPU needs only ~6.3 ms of the 16.7. */
    const char *kick_env = getenv("SSX3NX_DEKO_KICK");
    c->kick_draws = kick_env ? (unsigned)atoi(kick_env) : 0;
    c->next_kick = c->kick_draws;
    c->last_stats = armGetSystemTick();
    c->rt = &c->main;
    vkr_set_target(c, 640, 480, 16777215);
    c->squeeze = 0.75f;
    fprintf(stderr, "[DEKO] 1280x720, 3 frames, native GPU presentation, %u shader presets\n", PRESET_COUNT);
    return c;
fail:
    fprintf(stderr, "[DEKO] initialization failed\n");
    vkr_destroy(c);
    return NULL;
}

void vkr_destroy(VkrContext *c)
{
    if (!c)
        return;
    if (c->queue)
        dkQueueWaitIdle(c->queue);
    if (c->swap) {
        dkSwapchainDestroy(c->swap);
        xbox_FramebufferTakeBack();
    }
    if (c->cmd)
        dkCmdBufDestroy(c->cmd);
    if (c->queue)
        dkQueueDestroy(c->queue);
    for (unsigned i = 0; i < FRAMES; i++)
        if (c->frames[i].data)
            dkMemBlockDestroy(c->frames[i].data);
    if (c->textures)
        dkMemBlockDestroy(c->textures);
    if (c->images)
        dkMemBlockDestroy(c->images);
    if (c->desc)
        dkMemBlockDestroy(c->desc);
    if (c->code)
        dkMemBlockDestroy(c->code);
    if (c->dev)
        dkDeviceDestroy(c->dev);
    free(c);
}

static void target_size(VkrContext *c, Target *t, unsigned w, unsigned h, float z)
{
    if (t->w == w && t->h == h && t->z == z)
        return;
    flush_batch(c);
    t->w = w;
    t->h = h;
    t->z = z;
    t->inv_w = 1.f / w;
    t->inv_h = 1.f / h;
    t->inv_z = 1.f / z;
    t->scale = (float)t->color.h / h;
    c->scissor_valid = false;
}

int vkr_set_target(VkrContext *c, uint32_t w, uint32_t h, float z)
{
    if (!w || !h || z <= 0)
        return 0;
    target_size(c, &c->main, w, h, z);
    return 1;
}

void vkr_set_scissor(VkrContext *c, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    begin(c);
    DkScissor guest = {x, y, w, h};
    if (c->scissor_valid && !memcmp(&c->guest_scissor, &guest, sizeof guest))
        return;
    flush_batch(c);
    c->guest_scissor = guest;
    c->scissor_valid = true;
    Target *t = c->rt;
    float sx = (float)t->color.w / t->w, sy = t->scale;
    float dx = 0;
    if (t == &c->main && c->pillar) {
        sx = sy;
        dx = (t->color.w - t->w * sx) * 0.5f;
    }
    unsigned x0 = fmaxf(0, roundf(dx + x * sx)), y0 = roundf(y * sy);
    unsigned x1 = fminf(t->color.w, roundf(dx + (x + w) * sx)), y1 = fminf(t->color.h, roundf((y + h) * sy));
    DkScissor sc = {x0, y0, x1 > x0 ? x1 - x0 : 0, y1 > y0 ? y1 - y0 : 0};
    dkCmdBufSetScissors(c->cmd, 0, &sc, 1);
}

void vkr_clear_ds(VkrContext *c, int z, float value, int stencil, uint32_t ref)
{
    if (z || stencil) {
        begin(c);
        flush_batch(c);
        dkCmdBufClearDepthStencil(c->cmd, z, value, stencil ? 255 : 0, ref);
        c->depth_dirty |= c->rt == &c->main;
    }
}

void vkr_clear(VkrContext *c, const float rgba[4], int z, float value)
{
    begin(c);
    flush_batch(c);
    if (rgba)
        dkCmdBufClearColor(c->cmd, 0, DkColorMask_RGBA, rgba);
    vkr_clear_ds(c, z, value, 0, 0);
}

static Target *shadow(VkrContext *c, uint32_t key)
{
    for (unsigned i = 0; i < c->nrt; i++)
        if (c->shadows[i].color.key == key)
            return &c->shadows[i];
    return NULL;
}

int vkr_offscreen_use(VkrContext *c, uint32_t key, uint32_t w, uint32_t h, float scale, float z)
{
    begin(c);
    Target *t = shadow(c, key);
    if (!t) {
        if (c->nrt == NRT)
            return 0;
        t = &c->shadows[c->nrt];
        // Scale the rider maps only. Other swizzled surfaces retain their size.
        scale = w == 128 && h == 128 ? 1u << c->graphics.shadows : 1;
        if (!target(c, t, w * scale, h * scale, 4 + c->nrt))
            return 0;
        if (c->stats && c->nrt == 0)
            fprintf(stderr, "[GRAPHICS] shadow %ux%u -> %ux%u\n", w, h, t->color.w, t->color.h);
        c->nrt++;
        t->color.key = key;
    }
    target_size(c, t, w, h, z);
    if (c->rt != t) {
        flush_batch(c);
        dkCmdBufBarrier(c->cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
        bind_target(c, t);
    }
    return 1;
}

void vkr_offscreen_done(VkrContext *c)
{
    if (c->rt != &c->main) {
        flush_batch(c);
        dkCmdBufBarrier(c->cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
        bind_target(c, &c->main);
    }
}

VkrTex *vkr_offscreen_tex(VkrContext *c, uint32_t key)
{
    Target *t = shadow(c, key);
    return t ? &t->color : NULL;
}

int vkr_offscreen_size(VkrContext *c, uint32_t key, uint32_t *w, uint32_t *h)
{
    Target *t = shadow(c, key);
    if (!t)
        return 0;
    *w = t->w;
    *h = t->h;
    return 1;
}

static unsigned bucket(uint64_t key) { return (key ^ (key >> 32)) & (NIMAGE - 1); }
VkrTex *vkr_tex_find(VkrContext *c, uint64_t key)
{
    for (VkrTex *t = c->hash[bucket(key)]; t; t = t->next)
        if (t->key == key)
            return t;
    return NULL;
}

static void insert(VkrContext *c, VkrTex *t, uint64_t key)
{
    VkrTex **head = c->hash + bucket(key);
    t->key = key;
    t->next = *head;
    *head = t;
}

int deko_mips(VkrContext *c)
{
    return c->graphics.af != 0;
}
int deko_post(VkrContext *c)
{
    return c->graphics.smaa || c->graphics.ssao || c->graphics.rcas || c->level || c->tags;
}
int deko_blur(VkrContext *c)
{
    return c->tags;
}

static VkrTex *texture(VkrContext *c, uint64_t key, unsigned w, unsigned h, DkImageFormat fmt,
                       const void *data, size_t size, unsigned levels, unsigned block_bytes)
{
    unsigned id = c->count + FIRST_TEXTURE;
    VkrTex *t = &c->tex[c->count];
    unsigned flags = !block_bytes && levels > 1 ? DkImageFlags_Usage2DEngine : 0;
    if (id >= NIMAGE || !image_levels(c, t, w, h, fmt, flags, id, true, levels)) {
        c->purge = true;
        return NULL;
    }
    unsigned bytes = block_bytes ? ((w + 3) / 4) * ((h + 3) / 4) * block_bytes : w * h * 4;
    if (bytes > size || !upload(c, t, data, bytes))
        return NULL;
    size_t cursor = bytes;
    DkImageView view;
    dkImageViewDefaults(&view, &t->image);
    view.mipLevelCount = 1;
    DkImageRect rect = {0, 0, 0, w, h, 1};
    for (unsigned i = 1; i < levels; i++) {
        DkImageView prev = view;
        DkImageRect from = rect;
        view.mipLevelOffset = i;
        w = rect.width = w > 1 ? w / 2 : 1;
        h = rect.height = h > 1 ? h / 2 : 1;
        if (block_bytes) {
            bytes = ((w + 3) / 4) * ((h + 3) / 4) * block_bytes;
            if (cursor + bytes > size)
                return NULL;
            unsigned off = reserve(c, bytes, 256);
            if (off == UINT32_MAX)
                return NULL;
            stream_upload(c->cpu + off, (const uint8_t *)data + cursor, bytes);
            DkCopyBuf src = {c->gpu + off, 0, 0};
            dkCmdBufCopyBufferToImage(c->cmd, &src, &view, &rect, 0);
            cursor += bytes;
        } else {
            dkCmdBufBarrier(c->cmd, DkBarrier_Full, DkInvalidateFlags_Image);
            dkCmdBufBlitImage(c->cmd, &prev, &from, &view, &rect, DkBlitFlag_FilterLinear, 0);
        }
    }
    insert(c, t, key);
    c->count++;
    return t;
}

VkrTex *vkr_tex_create(VkrContext *c, uint64_t key, uint32_t w, uint32_t h, const uint32_t *p)
{
    return vkr_tex_create_ex(c, key, w, h, p, 0);
}
VkrTex *vkr_tex_create_ex(VkrContext *c, uint64_t key, uint32_t w, uint32_t h, const uint32_t *p, int mips)
{
    unsigned levels = 1;
    if (mips && deko_mips(c))
        for (unsigned n = w > h ? w : h; n > 1; n >>= 1)
            levels++;
    return texture(c, key, w, h, DkImageFormat_BGRA8_Unorm, p, w * h * 4, levels, 0);
}

VkrTex *vkr_tex_create_dxt(VkrContext *c, uint64_t key, uint32_t w, uint32_t h, uint32_t mips, const void *p,
                           size_t size, int dxt)
{
    DkImageFormat fmt = dxt == 1   ? DkImageFormat_RGBA_BC1
                        : dxt == 3 ? DkImageFormat_RGBA_BC2
                                   : DkImageFormat_RGBA_BC3;
    unsigned levels = 1;
    if (deko_mips(c))
        for (unsigned n = w > h ? w : h; n > 1 && levels < mips; n >>= 1)
            levels++;
    return texture(c, key, w, h, fmt, p, size, levels, dxt == 1 ? 8 : 16);
}

int vkr_tex_update(VkrContext *c, VkrTex *t, uint64_t key, const uint32_t *p)
{
    VkrTex **link = c->hash + bucket(t->key);
    while (*link && *link != t)
        link = &(*link)->next;
    if (!*link)
        return 0;
    begin(c);
    flush_batch(c);
    dkCmdBufBarrier(c->cmd, DkBarrier_Full, DkInvalidateFlags_Image);
    if (!upload(c, t, p, t->w * t->h * 4))
        return 0;
    *link = t->next;
    insert(c, t, key);
    return 1;
}

uint32_t vkr_tex_generation(VkrContext *c) { return c->serial; }
void vkr_tex_purge(VkrContext *c) { c->purge = true; }
uint32_t vkr_tex_flags(const VkrTex *t) { return 0; }
int vkr_has_bc7(VkrContext *c) { return 0; }
VkrTex *vkr_tex_create_bc7(VkrContext *c, uint64_t key, uint32_t w, uint32_t h, uint32_t mips, const void *p,
                           size_t size, uint32_t flags)
{
    return NULL;
}

static DkBlendFactor factor(unsigned f, bool alpha)
{
    if (f == 0 || f == 1)
        return f + 1;
    if (alpha && (f == 0x300 || f == 0x301))
        f += 2;
    if (alpha && (f == 0x306 || f == 0x307))
        f -= 2;
    if (f >= 0x300 && f <= 0x308)
        return DkBlendFactor_SrcColor + f - 0x300;
    if (f >= 0x8001 && f <= 0x8004)
        return DkBlendFactor_ConstColor + f - 0x8001;
    return DkBlendFactor_One;
}

static DkStencilOp stencil(unsigned op)
{
    switch (op) {
    case 0:
        return DkStencilOp_Zero;
    case 0x1e01:
        return DkStencilOp_Replace;
    case 0x1e02:
        return DkStencilOp_Incr;
    case 0x1e03:
        return DkStencilOp_Decr;
    case 0x150a:
        return DkStencilOp_Invert;
    case 0x8507:
        return DkStencilOp_IncrWrap;
    case 0x8508:
        return DkStencilOp_DecrWrap;
    default:
        return DkStencilOp_Keep;
    }
}

static void pipeline(VkrContext *c, const VkrDrawState *s, bool mask_write)
{
    if (c->pipeline_valid && c->mask_write == mask_write &&
        !memcmp(c->color_depth, s, COLOR_DEPTH_BYTES) &&
        !memcmp(c->stencil, &s->stencil_test, STENCIL_BYTES))
        return;
    memcpy(c->color_depth, s, COLOR_DEPTH_BYTES);
    memcpy(c->stencil, &s->stencil_test, STENCIL_BYTES);
    c->pipeline_valid = true;
    c->mask_write = mask_write;
    DkCmdBuf cmd = c->cmd;
    DkColorState color;
    dkColorStateDefaults(&color);
    dkColorStateSetBlendEnable(&color, 0, s->blend_enable);
    dkCmdBufBindColorState(cmd, &color);
    DkColorWriteState cw;
    dkColorWriteStateDefaults(&cw);
    dkColorWriteStateSetMask(&cw, 0, s->write_mask);
    dkColorWriteStateSetMask(&cw, 1, mask_write ? DkColorMask_R : 0);
    dkCmdBufBindColorWriteState(cmd, &cw);
    if (s->blend_enable) {
        DkBlendState b;
        dkBlendStateDefaults(&b);
        DkBlendOp op = s->blend_eq == 0x800a   ? DkBlendOp_Sub
                       : s->blend_eq == 0x800b ? DkBlendOp_RevSub
                       : s->blend_eq == 0x8007 ? DkBlendOp_Min
                       : s->blend_eq == 0x8008 ? DkBlendOp_Max
                                               : DkBlendOp_Add;
        dkBlendStateSetOps(&b, op, op);
        dkBlendStateSetFactors(&b, factor(s->blend_src, false), factor(s->blend_dst, false),
                               factor(s->blend_src, true), factor(s->blend_dst, true));
        dkCmdBufBindBlendState(cmd, 0, &b);
        const float *f = s->blend_color;
        dkCmdBufSetBlendConst(cmd, f[0], f[1], f[2], f[3]);
    }
    DkDepthStencilState d;
    dkDepthStencilStateDefaults(&d);
    d.depthTestEnable = s->depth_test;
    d.depthWriteEnable = s->depth_test && s->depth_write;
    d.depthCompareOp = (s->depth_func & 7) + 1;
    d.stencilTestEnable = s->stencil_test;
    if (s->stencil_test) {
        d.stencilFrontCompareOp = d.stencilBackCompareOp = (s->stencil_func & 7) + 1;
        d.stencilFrontFailOp = d.stencilBackFailOp = stencil(s->stencil_fail);
        d.stencilFrontDepthFailOp = d.stencilBackDepthFailOp = stencil(s->stencil_zfail);
        d.stencilFrontPassOp = d.stencilBackPassOp = stencil(s->stencil_zpass);
        dkCmdBufSetStencil(cmd, DkFace_FrontAndBack, s->stencil_write_mask, s->stencil_ref,
                           s->stencil_read_mask);
    }
    dkCmdBufBindDepthStencilState(cmd, &d);
}

typedef struct {
    float inv_w, inv_h, inv_z, fog, fx, fy, point, params;
    uint32_t vb, stride, program, constants;
    float squeeze, pillar, hud, edges;
    FragmentPush fragment;
    uint32_t raw;       /* uvec4 index of the raw input table (xbox_vsh.vert), 0 = rows */
} Push;
_Static_assert(offsetof(Push, fragment) == 64 && sizeof(FragmentPush) == 20, "fragment constants");
_Static_assert(offsetof(Push, raw) == 84, "raw input table");
_Static_assert(sizeof(VkrUniforms) <= 512, "combiner block");

static unsigned wrap(unsigned v) { return v == 1 ? 0 : v == 2 ? 1 : v == 4 ? 3 : 2; }

/* The hash narrows the lookup. Compare the entire exported program or
 * combiner state before using a precompiled shader. */
static const DkShader *lookup(VkrContext *c, unsigned kind, unsigned hash, const uint32_t *key,
                              unsigned words)
{
    unsigned lo = 0, hi = PRESET_COUNT;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (presets[mid].hash < hash)
            lo = mid + 1;
        else
            hi = mid;
    }
    for (; lo < PRESET_COUNT && presets[lo].hash == hash; lo++) {
        const Preset *p = &presets[lo];
        if (p->kind == kind && p->words == words && !memcmp(key, p->key, words * 4))
            return &c->variants[lo];
    }
    if (c->log_shaders && c->num_seen < 512) {
        for (unsigned i = 0; i < c->num_seen; i++)
            if (c->seen[i] == hash)
                return NULL;
        c->seen[c->num_seen++] = hash;
        static char line[136 * 8 * 9 + 32];
        int n = sprintf(line, "[%s] %08x", kind == 0 ? "VS" : kind & 1 ? "FS" : "FW", hash);
        for (unsigned i = 0; i < words; i++)
            n += sprintf(line + n, " %08x", key[i]);
        fprintf(stderr, "%s\n", line);
    }
    return NULL;
}

static const DkShader *fragment(VkrContext *c, const VkrDrawState *s, unsigned variant)
{
    uint32_t key[VKR_SPEC_WORDS], hash = !!s->w_buffer;
    vkr_spec_words(1, s, key);
    for (unsigned i = 0; i < VKR_SPEC_WORDS; i++)
        hash = hash * 16777619u ^ key[i];
    const DkShader *shader = lookup(c, variant + (s->w_buffer ? 2 : 1), hash, key, VKR_SPEC_WORDS);
    if (shader)
        return shader;
    c->fallback_fs++;
    return s->w_buffer ? &c->fw : &c->fs;
}

static void shaders(VkrContext *c, const DkShader *vs, const DkShader *fs)
{
    if (vs == c->bound_vs && fs == c->bound_fs)
        return;
    DkShader const *sh[] = {vs, fs};
    dkCmdBufBindShaders(c->cmd, DkStageFlag_Vertex | DkStageFlag_Fragment, sh, 2);
    bool same_layout = c->bound_vs && (vs == &c->vs) == (c->bound_vs == &c->vs);
    c->bound_vs = vs;
    c->bound_fs = fs;
    if (same_layout)
        return;
    if (vs != &c->vs) {
        dkCmdBufBindVtxAttribState(c->cmd, NULL, 0);
        dkCmdBufBindVtxBufferState(c->cmd, NULL, 0);
    } else {
        DkVtxBufferState b = {sizeof(VkrVertex), 0};
        DkVtxAttribState attr[8] = {0};
        for (unsigned i = 0; i < 8; i++) {
            attr[i].offset = i * 16;
            attr[i].size = DkVtxAttribSize_4x32;
            attr[i].type = DkVtxAttribType_Float;
        }
        dkCmdBufBindVtxAttribState(c->cmd, attr, 8);
        dkCmdBufBindVtxBufferState(c->cmd, &b, 1);
    }
}

/* Raw vertex inputs: copy the guest byte ranges and write the table
 * xbox_vsh.vert decodes them by, two uvec4 per input slot: {byte offset of
 * the first vertex's element, stride, kind, components}, then the immediate
 * value. Snapshot guest memory now, even for deferred draws. */
static bool prepare_raw(VkrContext *c, const VkrDrawState *s, uint32_t table[][8])
{
    unsigned roff[16], bytes = 0;
    if (s->raw_nranges > 16 || s->raw_nin > 16)
        return 0;
    for (unsigned i = 0; i < s->raw_nranges; i++) {
        roff[i] = reserve(c, s->raw_ranges[i].bytes + 4, 16);   /* + a word for unaligned reads */
        if (roff[i] == UINT32_MAX) {
            c->raw_fail++;
            return 0;
        }
        stream_upload(c->cpu + roff[i], s->raw_ranges[i].base, s->raw_ranges[i].bytes);
        bytes += s->raw_ranges[i].bytes;
    }
    c->raw_draws++;
    c->raw_bytes += bytes;
    if (bytes > c->raw_max)
        c->raw_max = bytes;
    for (unsigned k = 0; k < s->raw_nin; k++) {
        const VkrRawInput *in = &s->raw[k];
        uint32_t offset = in->kind >= 2 && in->range < s->raw_nranges ? roff[in->range] + in->offset : 0;
        table[k][0] = offset;
        table[k][1] = in->stride;
        table[k][2] = in->kind;
        table[k][3] = in->n;
        memcpy(&table[k][4], in->imm, 16);
    }
    return true;
}

static int draw(VkrContext *c, const void *vertices, unsigned bytes, unsigned stride, const uint32_t *idx,
                unsigned n, const VkrDrawState *s, unsigned raw_slots)
{
    begin(c);
    if (!c->white_ready) {
        uint32_t white = ~0u;
        if (!upload(c, &c->white, &white, 4))
            return 0;
        c->white_ready = true;
    }
    bool new_rc = c->rc_off == UINT32_MAX || memcmp(&c->uniforms, &s->u, sizeof s->u);
    unsigned ub = reserve(c, new_rc ? 768 : 256, 256);
    unsigned index_size = s->indices16 ? 2u : 4u;
    unsigned index_bytes = n * index_size;
    unsigned vb = reserve(c, bytes, 16), ib = reserve(c, index_bytes, 4);
    if (ub == UINT32_MAX || vb == UINT32_MAX || ib == UINT32_MAX)
        return 0;
    unsigned raw = raw_slots ? vb / 16 : 0;
    if (s->raw) {
        uint32_t table[16][8];
        if (!prepare_raw(c, s, table))
            return 0;
        unsigned toff = reserve(c, s->raw_nin * 32, 16);
        if (toff == UINT32_MAX)
            return 0;
        stream_upload(c->cpu + toff, table, s->raw_nin * 32);
        raw = toff / 16;
    }
    Target *t = c->rt;
    bool main = t == &c->main;
    bool soft = main && c->world && c->graphics.soft && s->topology == VKR_TOPO_POINTS && s->point_sprite &&
                s->blend_enable && s->depth_test;
    if (soft) {
        // Read-only depth can be tested and sampled at once. Order earlier
        // depth writes before the lookup. A particle that writes depth would
        // fade against itself, so give those a snapshot of the scene.
        if (!s->depth_write) {
            if (c->depth_dirty) {
                dkCmdBufBarrier(c->cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
                c->depth_dirty = false;
            }
        } else if (!c->depth_ready) {
            DkImageView src, dst;
            dkImageViewDefaults(&src, &t->depth.image);
            dkImageViewDefaults(&dst, &c->opaque.image);
            DkImageRect rect = {0, 0, 0, t->depth.w, t->depth.h, 1};
            dkCmdBufBarrier(c->cmd, DkBarrier_Full, DkInvalidateFlags_Image);
            dkCmdBufCopyImage(c->cmd, &src, &rect, &dst, &rect, 0);
            c->dirty = true;
            c->depth_ready = true;
        }
        unsigned id = s->depth_write ? c->opaque.id : t->depth.id;
        if (c->soft_depth != id) {
            DkResHandle depth = dkMakeTextureHandle(id, 10);
            dkCmdBufBindTextures(c->cmd, DkStage_Fragment, 4, &depth, 1);
            c->soft_depth = id;
        }
        c->soft_draws++;
    }
    // The mask starts clear. Until a rider can write it, terrain would
    // only write zeros. Afterwards all occluders must replace the tag.
    bool mask_write = c->tags && main && s->depth_test && s->depth_write && (s->write_mask & 7);
    if (mask_write && s->rider)
        c->has_rider = true;
    mask_write &= c->has_rider;
    if (c->stats && mask_write && s->rider) {
        if (s->rider == 255)
            c->player_tags++;
        else
            c->tagged++;
    }
    Push p = {t->inv_w,
              t->inv_h,
              t->inv_z,
              s->u.fog_enable ? s->u.fog_param[2] : 0,
              s->u.fog_param[0],
              s->u.fog_param[1],
              s->point_size * t->scale,
              s->point_params ? t->scale : 0,
              raw ? (raw_slots ? 1023u : UINT32_MAX) : vb / 16,
              raw ? 2 * raw_slots : stride,
              c->prog_off / 16,
              c->const_off / 16 - c->const_first,
              main ? c->squeeze : 1,
              main && c->pillar,
              main && !c->pillar ? s->hud_shift : 0,
              s->keep_edges,
              {s->alpha_func, s->alpha_ref, s->w_buffer ? t->inv_z : 0,
               256u | ((s->clip2d != 0) << 1) | (s->topology == VKR_TOPO_POINTS && s->point_sprite) |
                   (soft ? (s->blend_src == 1 ? 12u : 4u) : 0u),
               mask_write ? s->rider : 0},
              raw};
    stream_upload(c->cpu + ub, &p, sizeof p);
    if (stride && !raw) {
        static const uint32_t dense[16] = {1,3,5,7,9,11,13,15,17,19,21,23,25,27,29,31};
        /* The first 96 bytes are shared with the fragment stage. */
        _Static_assert(sizeof(Push) <= 96, "vertex column offsets");
        stream_upload(c->cpu + ub + 96, s->columns ? s->columns : dense, 64);
    }
    if (new_rc) {
        c->rc_off = ub + 256;
        stream_upload(c->cpu + c->rc_off, &s->u, sizeof s->u);
        c->uniforms = s->u;
    }
    stream_upload(c->cpu + vb, vertices, bytes);
    stream_upload(c->cpu + ib, s->indices16 ? (const void *)s->indices16 : idx, index_bytes);
    DkCmdBuf cmd = c->cmd;
    visible(c, DkBarrier_None);
    if (stride && !c->program)
        c->fallback_vs++;
    /* Shader selection also depends on the draw-specific discard paths.
     * With the same combiner block we can reuse the previous lookup. */
    const DkShader *fs = c->bound_fs;
    unsigned variant = soft ? 4 : mask_write ? 2 : 0;
    // Match the unclipped presets in build_deko_shaders.py. Zero-alpha
    // fragments can skip the blend only when no other writes are possible.
    if (!soft && !s->clip2d && !s->w_buffer) {
        bool translucent = !s->depth_write && !s->stencil_test && s->blend_enable &&
                           s->blend_eq == 0x8006 && s->blend_src == 0x302 && s->blend_dst == 0x303;
        variant = translucent ? 10 : variant + 6;
    }
    // Without depth or stencil writes, even alpha-tested particles can
    // reject hidden pixels before sampling the texture and scene depth.
    if (soft && !s->clip2d && !s->w_buffer && !s->depth_write && !s->stencil_test)
        variant = 12;
    if (new_rc || c->last_alpha != s->alpha_func || c->last_w != s->w_buffer || variant != c->last_variant) {
        fs = fragment(c, s, variant);
        c->last_variant = variant;
        c->last_alpha = s->alpha_func;
        c->last_w = s->w_buffer;
    } else if (fs == &c->fw || fs == &c->fs)
        c->fallback_fs++;
    shaders(c, stride ? (c->program ? c->program : &c->vsh) : &c->vs, fs);
    pipeline(c, s, mask_write);
    dkCmdBufBindUniformBuffer(cmd, DkStage_Vertex, 1, c->gpu + ub, 256);
    if (!c->draws || memcmp(&c->fragment_push, &p.fragment, sizeof p.fragment)) {
        dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 1, c->gpu + ub, 256);
        c->fragment_push = p.fragment;
    }
    if (new_rc)
        dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 4, c->gpu + c->rc_off, 512);
    DkResHandle handles[4];
    for (unsigned i = 0; i < 4; i++) {
        unsigned samp = wrap(s->addr_u[i]) | (wrap(s->addr_v[i]) << 2) | (s->linear[i] ? 16 : 0);
        if (c->graphics.shadows && s->tex[i] && s->tex[i]->id >= 4 && s->tex[i]->id < 4 + NRT)
            samp |= 16;
        if (s->linear[i] && s->tex[i] && s->tex[i]->levels > 1 && s->depth_test)
            samp += 16 * c->graphics.af;
        handles[i] = dkMakeTextureHandle(s->tex[i] ? s->tex[i]->id : 1, samp);
    }
    if (!c->draws || memcmp(handles, c->handles, sizeof handles)) {
        dkCmdBufBindTextures(cmd, DkStage_Fragment, 0, handles, 4);
        memcpy(c->handles, handles, sizeof handles);
    }
    if (!stride)
        dkCmdBufBindVtxBuffer(cmd, 0, c->gpu + vb, bytes);
    /* All indices live in this frame's upload block. firstIndex is in
     * elements and ib is aligned to four bytes for both formats. */
    if (!c->draws || c->index_size != index_size) {
        dkCmdBufBindIdxBuffer(cmd, s->indices16 ? DkIdxFormat_Uint16 : DkIdxFormat_Uint32, c->gpu);
        c->index_size = index_size;
    }
    static const DkPrimitive prim[] = {DkPrimitive_Triangles, DkPrimitive_Lines, DkPrimitive_Points,
                                       DkPrimitive_TriangleStrip};
    dkCmdBufDrawIndexed(cmd, prim[s->topology], n, 1, s->indices16 ? ib / 2 : ib / 4, 0, 0);
    c->depth_dirty |= main && s->depth_test && s->depth_write;
    if (++c->draws == c->next_kick) {
        kick(c);
        c->next_kick += c->kick_draws;
    }
    return 1;
}

static void flush_batch(VkrContext *c)
{
    DrawBatch *b = &c->batch;
    if (!b->count)
        return;
    unsigned count = b->count;
    b->count = 0;
    bool strip = b->restart;
    if (strip)
        dkCmdBufSetPrimitiveRestart(c->cmd, true, UINT16_MAX);
    if (!draw(c, b->data, b->bytes, b->stride, NULL, count, &b->state, b->raw_slots))
        fprintf(stderr, "[DEKO] batch upload failed at %u bytes\n", c->used);
    if (strip)
        dkCmdBufSetPrimitiveRestart(c->cmd, false, 0);
}

/* Strip restart owns 0xffff. Use only selectors 0..62 and leave the
 * low ten bits for a vertex within the original raw input table. */
static bool small_rows(const uint16_t *idx, unsigned n)
{
    uint16x8_t high = vdupq_n_u16(0);
    while (n >= 8) {
        high = vmaxq_u16(high, vld1q_u16(idx));
        idx += 8;
        n -= 8;
    }
    if (vmaxvq_u16(high) >= 1024)
        return false;
    while (n--)
        if (*idx++ >= 1024)
            return false;
    return true;
}

/* Only join adjacent draws with identical material, shader inputs and
 * raster state. The target, scissor, program and constant setters flush
 * before changing their state. A restart resets strip winding as well. */
static int draw_rows(VkrContext *c, const void *v, unsigned nv, unsigned stride,
                     const uint32_t *idx, unsigned n, const VkrDrawState *s)
{
    unsigned bytes = nv * (stride ? stride * 16 : sizeof(VkrVertex));
    DrawBatch *b = &c->batch;
    unsigned slots = s->raw ? s->raw_nin : 0;
    begin(c);
    /* Leave room for the entire pending batch and alignment. The raw
     * fetch planner limits each draw to 4 MiB plus range padding. Near
     * the end of the frame arena report failures to the caller directly. */
    bool room = UP - c->used >= (4u << 20) + sizeof *b + 4096;
    bool eligible = s->raw ? (c->batch_raw && slots && slots <= 16 && s->indices16 &&
                              n <= 512 && small_rows(s->indices16, n))
                           : (n <= 64 && nv && bytes <= 4096);
    if (!c->batching || !n || !room || !eligible ||
        (s->topology == VKR_TOPO_TRIANGLES && n % 3) ||
        (s->topology == VKR_TOPO_LINES && n % 2)) {
        flush_batch(c);
        return draw(c, v, bytes, stride, idx, n, s, 0);
    }
    if (slots) {
        bytes = slots * 32;
        nv = 1024;
    }
    if (b->count && (b->raw_slots != slots || b->vertices >= 63 * 1024 ||
                     b->stride != stride || b->bytes + bytes > sizeof b->data ||
                     b->count + n + 1 > sizeof b->indices / sizeof b->indices[0] ||
                     memcmp(&b->state, s, offsetof(VkrDrawState, columns))))
        flush_batch(c);
    if (slots) {
        unsigned offset = b->count ? b->bytes : 0;
        if (!prepare_raw(c, s, (uint32_t (*)[8])(b->data + offset)))
            return 0;
    }
    if (!b->count) {
        b->restart = false;
        b->raw_slots = slots;
        b->state = *s;
        b->state.raw = NULL;
        b->state.raw_ranges = NULL;
        b->state.indices16 = b->indices;
        b->bytes = b->vertices = 0;
        b->stride = stride;
    } else {
        c->merged_frame++;
        if (s->topology == VKR_TOPO_STRIP) {
            b->restart = true;
            b->indices[b->count++] = UINT16_MAX;
        }
    }
    if (!slots)
        memcpy(b->data + b->bytes, v, bytes);
    b->bytes += bytes;
    uint16_t *out = b->indices + b->count;
    if (s->indices16) {
        for (unsigned i = 0; i < n; ++i)
            out[i] = b->vertices + s->indices16[i];
    } else {
        for (unsigned i = 0; i < n; ++i)
            out[i] = b->vertices + idx[i];
    }
    b->count += n;
    b->vertices += nv;
    return 1;
}

int vkr_draw(VkrContext *c, const VkrVertex *v, uint32_t nv, const uint32_t *idx, uint32_t n,
             const VkrDrawState *s)
{
    return draw_rows(c, v, nv, 0, idx, n, s);
}

/* Sparse presets read a dense block starting at slot zero. Compare raw bits
 * while gathering into cached memory, never reading back the GPU upload. */
static bool upload_constants(VkrContext *c, const float (*constants)[4])
{
    unsigned bytes = c->const_count * 16;
    if (c->const_slots) {
        uint32x4_t diff = vdupq_n_u32(0);
        for (unsigned i = 0; i < c->const_count; i++) {
            float32x4_t v = vld1q_f32(constants[c->const_slots[i]]);
            float32x4_t prev = vld1q_f32(c->constants[i]);
            diff = vorrq_u32(diff, veorq_u32(vreinterpretq_u32_f32(v), vreinterpretq_u32_f32(prev)));
            vst1q_f32(c->constants[i], v);
        }
        if (c->const_off != UINT32_MAX && !vmaxvq_u32(diff))
            return true;
    } else {
        constants += c->const_first;
        if (c->const_off != UINT32_MAX && !memcmp(c->constants, constants, bytes))
            return true;
        memcpy(c->constants, constants, bytes);
    }
    flush_batch(c);
    c->const_off = reserve(c, bytes, 16);
    if (c->const_off == UINT32_MAX)
        return false;
    stream_upload(c->cpu + c->const_off, c->constants, bytes);
    return true;
}

int vkr_draw_vsh(VkrContext *c, const float *v, uint32_t nv, uint32_t stride, const uint32_t *prog,
                 uint32_t len, uint32_t hash, const float (*constants)[4], const uint32_t *idx, uint32_t n,
                 const VkrDrawState *s)
{
    begin(c);
    if (c->prog_len != len || c->prog_hash != hash) {
        flush_batch(c);
        if (!len || len > 136)
            return 0;
        const DkShader *program = lookup(c, 0, hash, prog, len * 8);
        if (!program) {
            unsigned off = reserve(c, len * 32, 16);
            if (off == UINT32_MAX)
                return 0;
            stream_upload(c->cpu + off, prog, len * 32);
            c->prog_off = off;
        }
        const Preset *preset = program ? &presets[program - c->variants] : NULL;
        c->const_slots = preset ? preset->const_slots : NULL;
        unsigned first = 0, count;
        if (c->const_slots)
            count = preset->slot_count;
        else
            vsh_constant_range(prog, len, &first, &count);
        if (first != c->const_first || count != c->const_count) {
            c->const_off = UINT32_MAX;
            c->const_first = first;
            c->const_count = count;
        }
        c->program = program;
        c->prog_len = len;
        c->prog_hash = hash;
    }
    if (!upload_constants(c, constants))
        return 0;
    if (!stride)
        stride = 1;
    if (s->raw)
        return draw_rows(c, NULL, 0, 1, idx, n, s);
    if (s->columns) {
        flush_batch(c);
        return draw(c, v + stride * 4, s->column_vecs * 16, 1, idx, n, s, 0);
    }
    return draw_rows(c, v, nv, stride, idx, n, s);
}

static bool open_display(VkrContext *c)
{
    if (!xbox_FramebufferHandOver())
        return false;
    NWindow *win = nwindowGetDefault();
    nwindowSetDimensions(win, W, H);
    const DkImage *imgs[FRAMES];
    for (int i = 0; i < FRAMES; i++)
        imgs[i] = &c->display[i].image;
    DkSwapchainMaker sm;
    dkSwapchainMakerDefaults(&sm, c->dev, win, imgs, FRAMES);
    c->swap = dkSwapchainCreate(&sm);
    if (!c->swap) {
        xbox_FramebufferTakeBack();
        return false;
    }
    dkSwapchainSetSwapInterval(c->swap, 1);
    fprintf(stderr, "[DEKO] swapchain ready\n");
    return true;
}

extern unsigned xbox_FramebufferGammaSerial(void);

static int present(VkrContext *c)
{
    unsigned menu = graphics_menu(NULL);
    if (menu && menu != c->menu_serial) {
        static uint32_t pixels[MENU_W * MENU_H];
        menu = graphics_menu(pixels);
        if (menu && upload(c, &c->menu, pixels, sizeof pixels))
            c->menu_serial = menu;
        else
            menu = 0;
    }
    unsigned ov = xbox_FramebufferOverlayPixels(NULL, OVW, OVH);
    unsigned gamma = xbox_FramebufferGammaSerial();
    if (ov && ov != c->overlay_serial) {
        static uint32_t pixels[OVW * OVH];
        xbox_FramebufferOverlayPixels(pixels, OVW, OVH);
        if (upload(c, &c->overlay, pixels, sizeof pixels))
            c->overlay_serial = ov;
    }
    bool lut = xbox_FramebufferGammaLut() != NULL;
    if (lut && (gamma != c->gamma_serial || !c->gamma_serial)) {
        uint32_t pixels[256];
        xbox_FramebufferGammaTexels(pixels);
        if (upload(c, &c->ramp, pixels, sizeof pixels))
            c->gamma_serial = gamma;
    }
    unsigned off = reserve(c, 256, 256);
    if (off == UINT32_MAX || (!c->swap && !open_display(c)))
        return -1;
    uint64_t start = c->stats ? armGetSystemTick() : 0;
    int slot = dkQueueAcquireImage(c->queue, c->swap);
    if (c->stats)
        c->acquire_ticks += armGetSystemTick() - start;
    if (slot < 0)
        return -1;
    DkCmdBuf cmd = c->cmd;
    visible(c, DkBarrier_Fragments);
    DkImageView view;
    dkImageViewDefaults(&view, &c->display[slot].image);
    dkCmdBufBindRenderTarget(cmd, &view, NULL);
    DkViewport vp = {0, 0, W, H, 0, 1};
    DkScissor sc = {0, 0, W, H};
    dkCmdBufSetViewports(cmd, 0, &vp, 1);
    dkCmdBufSetScissors(cmd, 0, &sc, 1);
    shaders(c, &c->screen, menu ? &c->menu_present : &c->present);
    VkrDrawState state = {.write_mask = 15};
    pipeline(c, &state, false);
    const float p[] = {
        0, 0, W, H, OVW, OVH, lut, ov != 0, menu == 1 ? 608 : 320, menu == 1 ? 32 : (H - MENU_H) / 2};
    stream_upload(c->cpu + off, p, sizeof p);
    dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 1, c->gpu + off, 256);
    DkResHandle textures[] = {dkMakeTextureHandle(c->main.color.id, 10), dkMakeTextureHandle(2, 10),
                              dkMakeTextureHandle(3, 10), dkMakeTextureHandle(MENU, 10)};
    dkCmdBufBindTextures(cmd, DkStage_Fragment, 0, textures, menu ? 4 : 3);
    dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
    return slot;
}

/* Measure CPU-side returns from present, including queue backpressure.
 * These timestamps cannot tell when a frame actually reached scanout. */
static void trace_present(VkrContext *c, uint64_t now)
{
    uint64_t last = c->last_present;
    c->last_present = now;
    if (!last)
        return;
    uint64_t freq = armGetSystemTickFreq();
    c->incoming[c->interval_count] = c->draws + c->merged_frame;
    c->intervals[c->interval_count++] = ((now - last) * 1000000 + freq / 2) / freq;
    if (c->interval_count == 60) {
        char line[60 * 12 + 1], draws[60 * 12 + 1];
        int n = 0;
        for (unsigned i = 0; i < c->interval_count; ++i)
            n += snprintf(line + n, sizeof line - n, " %u", c->intervals[i]);
        n = 0;
        for (unsigned i = 0; i < c->interval_count; ++i)
            n += snprintf(draws + n, sizeof draws - n, " %u", c->incoming[i]);
        fprintf(stderr, "[DRAWS]%s [PACE] present us%s\n", draws, line);
        c->interval_count = 0;
    }
}

int vkr_flip_submit(VkrContext *c)
{
    begin(c);
    flush_batch(c);
    Frame *f = &c->frames[c->frame];
    // A cut or loading transition can lack a world/HUD boundary.
    if (c->level) {
        c->camera = false;
        vkr_scene_run(c);
    }
    if (c->measured)
        dkCmdBufReportCounter(c->cmd, DkCounter_Timestamp, c->gpu + 16);
    /* The display image wait goes into the queue at acquisition and holds
     * back everything submitted after it. Start the scene first, so only
     * the final pass waits for scanout to release an image. */
    kick(c);
    int slot = c->hold ? -1 : present(c);
    uint64_t start = c->stats ? armGetSystemTick() : 0;
    dkQueueSubmitCommands(c->queue, dkCmdBufFinishList(c->cmd));
    dkQueueSignalFence(c->queue, &f->fence, true);
    f->pending = true;
    if (c->pace_budget) {
        bool racing = slot >= 0 && ssx3_InGame() && !ssx3_InGameMenuUp();
        int64_t delay = present_delay(&c->deadline, racing ? nx_present_clock_ns() : 0, c->pace_budget);
        if (delay > 50000) {
            /* Let the GPU work while the executor waits for the next presentation. */
            dkQueueFlush(c->queue);
            if (c->stats)
                c->submit_ticks += armGetSystemTick() - start;
            svcSleepThread(delay);
            if (c->stats)
                start = armGetSystemTick();
            c->pace_ns += delay;
        }
    }
    if (slot >= 0)
        dkQueuePresentImage(c->queue, c->swap, slot);
    else
        dkQueueFlush(c->queue); /* Hidden transitions still need their fences submitted. */
    /* Sample before either diagnostic writes to the log. */
    uint64_t now = c->stats || c->trace_pacing ? armGetSystemTick() : 0;
    if (c->stats) {
        c->submit_ticks += now - start;
        c->stat_frames++;
        c->batches += c->draws;
        c->merged += c->merged_frame;
        if (now - c->last_stats >= armGetSystemTickFreq()) {
            double ms = 1000.0 / (armGetSystemTickFreq() * c->stat_frames);
            fprintf(stderr,
                    "[DEKO] %u frames, avg ms fence %.2f acquire %.2f submit %.2f, "
                    "%u draws, generic VS %u FS %u, upload %u KiB, GPU span avg %.2f max %.2f ms (%u), "
                    "raw %u draws %llu KiB max %u KiB fail %u merged %u\n",
                    c->stat_frames, c->fence_ticks * ms, c->acquire_ticks * ms, c->submit_ticks * ms,
                    c->batches, c->fallback_vs, c->fallback_fs, c->used >> 10,
                    c->gpu_samples ? c->gpu_ns / (1e6 * c->gpu_samples) : 0,
                    c->gpu_max_ns / 1e6, c->gpu_samples, c->raw_draws,
                    (unsigned long long)(c->raw_bytes >> 10), c->raw_max >> 10, c->raw_fail, c->merged);
            c->merged = 0;
            if (c->world)
                fprintf(stderr, "[GRAPHICS] %up soft %u player %u rivals %u\n", scene_height[f->level],
                        c->soft_draws, c->player_tags, c->tagged);
            c->soft_draws = c->player_tags = c->tagged = 0;
            if (c->trace_pacing && c->pace_budget)
                fprintf(stderr, "[PACER] requested %.3f ms/frame\n", c->pace_ns / (1e6 * c->stat_frames));
            c->pace_ns = 0;
            c->raw_draws = c->raw_fail = c->raw_max = 0;
            c->raw_bytes = 0;
            c->stat_frames = c->batches = c->fallback_vs = c->fallback_fs = 0;
            c->gpu_samples = 0;
            c->gpu_ns = c->gpu_max_ns = 0;
            c->fence_ticks = c->acquire_ticks = c->submit_ticks = 0;
            c->last_stats = now;
        }
    }
    if (c->trace_pacing) {
        if (slot >= 0)
            trace_present(c, now);
        else {
            c->last_present = 0;
            c->interval_count = 0;
        }
    }
    c->recording = false;
    c->rt = &c->main;
    c->frame = (c->frame + 1) % FRAMES;
    c->camera = false;
    Graphics next = graphics_current();
    // Texture cache entries include all levels only when filtering is on.
    if (!!next.af != !!c->graphics.af)
        c->purge = true;
    if (next.shadows != c->graphics.shadows) {
        dkQueueWaitIdle(c->queue);
        c->image_pos = c->shadow_base;
        memset(c->shadows, 0, sizeof c->shadows);
        c->nrt = 0;
        c->serial++;
    }
    c->graphics = next;
    if (c->purge) {
        dkQueueWaitIdle(c->queue);
        memset(c->hash, 0, sizeof c->hash);
        c->count = c->tex_pos = 0;
        c->serial++;
        c->purge = false;
    }
    c->draws = c->merged_frame = 0;
    c->next_kick = c->kick_draws;
    return 0;
}

void vkr_set_hold(VkrContext *c, int hold) { c->hold = hold; }
void vkr_set_pillarbox(VkrContext *c, int on)
{
    if (c->pillar != !!on) {
        flush_batch(c);
        c->pillar = !!on;
        c->scissor_valid = false;
    }
}
void vkr_set_aspect(VkrContext *c, float aspect)
{
    float squeeze = aspect > 1.34f ? 4.f / (3.f * aspect) : 1;
    if (squeeze != c->squeeze) {
        flush_batch(c);
        c->squeeze = squeeze;
    }
}
int vkr_set_display(VkrContext *c, uint32_t w, uint32_t h, float scale) { return 0; }
uint32_t vkr_width(const VkrContext *c) { return c->main.w; }
uint32_t vkr_height(const VkrContext *c) { return c->main.h; }
void vkr_info(VkrContext *c, uint32_t *w, uint32_t *h, uint32_t *msaa, uint64_t *bytes)
{
    if (w)
        *w = W;
    if (h)
        *h = H;
    if (msaa)
        *msaa = 1;
    if (bytes)
        *bytes = c->tex_pos;
}

void vkr_scene_set(VkrContext *c, const VkrScene *s)
{
    c->scene = *s;
    c->camera = true;
}

// Render into a separate image, then exchange the two color targets. Their
// descriptors stay fixed, so the HUD can resume on the result without a copy.
static void post_pass(VkrContext *c, DkShader *fs, VkrTex *dst, unsigned src, unsigned aux, unsigned lut)
{
    DkCmdBuf cmd = c->cmd;
    visible(c, DkBarrier_Fragments);
    DkImageView view;
    dkImageViewDefaults(&view, &dst->image);
    dkCmdBufBindRenderTarget(cmd, &view, NULL);
    DkViewport vp = {0, 0, dst->w, dst->h, 0, 1};
    DkScissor sc = {0, 0, dst->w, dst->h};
    dkCmdBufSetViewports(cmd, 0, &vp, 1);
    dkCmdBufSetScissors(cmd, 0, &sc, 1);
    shaders(c, &c->screen, fs);
    bool motion = fs == &c->motion || fs == &c->motion_low;
    DkResHandle images[] = {dkMakeTextureHandle(src, fs == &c->occlusion ? 10 : 26),
                            dkMakeTextureHandle(aux, motion ? 10 : 26),
                            dkMakeTextureHandle(lut, motion ? 10 : 26)};
    dkCmdBufBindTextures(cmd, DkStage_Fragment, 0, images, 3);
    if (fs == &c->edges) {
        const float black[4] = {0};
        dkCmdBufClearColor(cmd, 0, DkColorMask_RGBA, black);
    }
    dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
    if (dst == &c->temp) {
        VkrTex prev = c->main.color;
        c->main.color = c->temp;
        c->temp = prev;
    }
}

void vkr_scene_run(VkrContext *c)
{
    if ((!c->level && (!c->camera || !deko_post(c) || c->rt != &c->main)) || !c->recording)
        return;
    // Commit deferred scene geometry before postprocessing changes the
    // target, consumes depth and rider tags or switches to the HUD.
    flush_batch(c);
    Graphics g = c->graphics;
    unsigned off = reserve(c, 256, 256);
    if (off == UINT32_MAX) {
        if (c->level) {
            swap_resolution(c, c->level);
            c->level = 0;
            bind_target(c, &c->main);
        }
        return;
    }
    if (g.smaa && !c->tables) {
        if (!upload(c, &c->area, areaTexBytes, AREATEX_SIZE) ||
            !upload(c, &c->search, searchTexBytes, SEARCHTEX_SIZE))
            g.smaa = 0;
        else
            c->tables = true;
    }
    bool restore_scissor = c->scissor_valid;
    DkScissor scissor = c->guest_scissor;
    float p[56] = {0};
    memcpy(p, c->scene.inv_m, sizeof c->scene.inv_m);
    p[36] = g.blur * 0.18f;
    p[37] = c->main.color.w;
    p[38] = c->main.color.h;
    p[16] = c->main.w;
    p[17] = c->main.h;
    p[18] = c->main.z;
    if (c->camera && c->tags) {
        motion_reproject(p + 20, c->scene.inv_m, c->scene.prev_m, p + 16, p[37], p[38]);
        for (unsigned i = 0; i < 8; i++) {
            p[40 + 2 * i] = c->scene.rider_v[i][0] * p[36] / p[16];
            p[41 + 2 * i] = c->scene.rider_v[i][1] * p[36] / p[17];
        }
    }
    p[19] = g.rcas * 0.25f;
    stream_upload(c->cpu + off, p, sizeof p);
    dkCmdBufBindUniformBuffer(c->cmd, DkStage_Fragment, 1, c->gpu + off, 256);
    VkrDrawState state = {.write_mask = 15};
    pipeline(c, &state, false);
    if (c->camera && c->tags && !c->scene.off)
        post_pass(c, g.blur == 1 ? &c->motion_low : &c->motion, &c->temp, c->main.color.id, c->main.depth.id, c->riders.id);
    c->tags = false;
    if (g.ssao && c->camera) {
        post_pass(c, &c->occlusion, &c->ao, c->main.depth.id, 1, 1);
        post_pass(c, &c->composite, &c->temp, c->main.color.id, c->ao.id, 1);
    }
    if (g.smaa) {
        post_pass(c, &c->edges, &c->edge_map, c->main.color.id, 1, 1);
        post_pass(c, &c->weights, &c->weight_map, c->edge_map.id, AREA, SEARCH);
        post_pass(c, &c->blend, &c->temp, c->main.color.id, c->weight_map.id, 1);
    }
    bool scaled = c->level != 0;
    if (scaled) {
        unsigned source = c->main.color.id;
        swap_resolution(c, c->level);
        c->level = 0;
        post_pass(c, g.fsr ? &c->easu : &c->upscale, &c->main.color, source, 1, 1);
    }
    if (g.rcas)
        post_pass(c, &c->sharpen, &c->temp, c->main.color.id, 1, 1);
    dkCmdBufBarrier(c->cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
    bind_target(c, &c->main);
    if (scaled)
        dkCmdBufClearDepthStencil(c->cmd, true, 1, 255, 0);
    c->depth_dirty = true;
    if (restore_scissor)
        vkr_set_scissor(c, scissor.x, scissor.y, scissor.width, scissor.height);
    c->rc_off = UINT32_MAX;
    memset(c->handles, 0xff, sizeof c->handles);
    c->fragment_push.alpha = UINT32_MAX;
    if (c->stats && !(c->post_frames++ % 600))
        fprintf(stderr, "[GRAPHICS] scene pass %u\n", c->post_frames);
}

void vkr_speedlines(VkrContext *c, float strength, float t, float x, float y) {}
int vkr_read_back(VkrContext *c, uint8_t *p) { return 0; }
const uint8_t *vkr_frame_pixels(VkrContext *c, int slot) { return NULL; }
const uint8_t *vkr_frame_pixels_full(VkrContext *c, int slot, uint32_t *w, uint32_t *h) { return NULL; }
void vkr_frame_release(VkrContext *c, int slot) {}
