#include "graphics.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>

extern const char *nx_exe_dir(void);
extern int ssx3_GraphicsScreen(void);
extern int __real_usb_gamepad_report(int pad, uint8_t *out, int max);

static atomic_uint current;
// The input thread owns edits. The renderer reads one coherent snapshot,
// using the packed value as the key for its cached menu texture.
static atomic_uint page;
static int labels;
enum { UP = 1, DOWN = 2, LEFT = 4, RIGHT = 8, MINUS = 32, CONFIRM = 256, CANCEL = 512 };
enum { ROW = 2, OPTIONS = 6, ERROR_BIT = 31, ROWS = 9 };
static const uint8_t counts[ROWS] = {5, 2, 2, 4, 2, 2, 4, 2, 3};
static unsigned pack(Graphics g)
{
    return g.af | g.smaa << 3 | g.ssao << 4 | g.rcas << 5 | g.dynamic << 7 | g.fsr << 8 | g.blur << 9 |
           g.soft << 11 | g.shadows << 12;
}

static Graphics unpack(unsigned v)
{
    return (Graphics){v & 7,      v >> 3 & 1, v >> 4 & 1,  v >> 5 & 3, v >> 7 & 1,
                      v >> 8 & 1, v >> 9 & 3, v >> 11 & 1, v >> 12 & 3};
}

static char path[552];
static const unsigned levels[] = {0, 1, 2, 4, 8};

Graphics graphics_current(void)
{
    return unpack(atomic_load(&current));
}

static void report(Graphics g)
{
    fprintf(stderr,
            "[GRAPHICS] AF %u SMAA %u SSAO %u RCAS %u dynamic %u FSR %u blur %u soft %u shadows %ux\n",
            levels[g.af], g.smaa, g.ssao, g.rcas, g.dynamic, g.fsr, g.blur, g.soft, 1u << g.shadows);
}

static int setting(const char *key, int saved, int max)
{
    const char *v = getenv(key);
    int n = v ? atoi(v) : saved;
    return n >= 0 && n <= max ? n : 0;
}

void graphics_init(void)
{
    const char *layout = getenv("SSX3NX_PS2_CONTROLS");
    labels = layout && *layout == '1';
    snprintf(path, sizeof path, "%s/graphics.cfg", nx_exe_dir());
    FILE *f = fopen(path, "r");
    // Defaults in save-file units. Older Switch env files always set
    // RECOMP_ANISO=0 and RECOMP_SHADOW_RES=1, even for a fresh install.
    static const unsigned defaults[ROWS] = {4, 0, 0, 2, 1, 1, 1, 1, 1};
    unsigned v[ROWS];
    memcpy(v, defaults, sizeof v);
    int loaded = 0;
    if (f) {
        unsigned version = 0;
        if (fscanf(f, "v%u", &version) == 1 && (version == 1 || version == 2)) {
            loaded = 1;
            for (int i = 0; i < (version == 1 ? 4 : ROWS); i++)
                if (fscanf(f, "%u", &v[i]) != 1 || (i ? v[i] >= counts[i] : v[i] > 8))
                    loaded = 0;
        }
        fclose(f);
    }
    if (!loaded)
        memcpy(v, defaults, sizeof v);
    unsigned af = setting("SSX3NX_AF", v[0], 16);
    Graphics g = {0,
                  setting("SSX3NX_SMAA", v[1], 1),
                  setting("SSX3NX_SSAO", v[2], 1),
                  setting("SSX3NX_RCAS", v[3], 3),
                  setting("SSX3NX_DRS", v[4], 1),
                  setting("SSX3NX_FSR", v[5], 1),
                  setting("SSX3NX_BLUR", v[6], 3),
                  setting("SSX3NX_SOFT", v[7], 1),
                  setting("SSX3NX_SHADOWS", v[8], 2)};
    while (g.af < 4 && af >= levels[g.af + 1])
        g.af++;
    atomic_store(&current, pack(g));
    report(g);
}

static int save(Graphics g)
{
    FILE *f = fopen(path, "w");
    if (!f)
        return 0;
    int ok = fprintf(f, "v2 %u %u %u %u %u %u %u %u %u\n", levels[g.af], g.smaa, g.ssao, g.rcas, g.dynamic,
                     g.fsr, g.blur, g.soft, g.shadows) > 0;
    return fclose(f) == 0 && ok;
}

// Intercept player 1 at the OHCI report boundary. Keep the parent menu
// stationary and consume the closing button until release.
int __wrap_usb_gamepad_report(int pad, uint8_t *out, int max)
{
    int n = __real_usb_gamepad_report(pad, out, max);
    if (pad || n < 20)
        return n;
    static unsigned prev, row, open, drain, error;
    static Graphics edit;
    unsigned held = out[2] | (out[4] ? CONFIRM : 0) | (out[5] ? CANCEL : 0);
    unsigned down = held & ~prev;
    prev = held;
    uint8_t *fields[] = {&edit.af,  &edit.smaa, &edit.ssao, &edit.rcas,   &edit.dynamic,
                         &edit.fsr, &edit.blur, &edit.soft, &edit.shadows};
    unsigned screen = ssx3_GraphicsScreen();
    if (!screen || (open && open != screen))
        open = 0;
    if (!open && screen && (down & MINUS)) {
        open = screen;
        row = error = 0;
        edit = graphics_current();
        fprintf(stderr, "[GRAPHICS] opened from screen %u\n", screen);
    } else if (open) {
        if (down & (MINUS | CANCEL))
            open = 0;
        else if (down & CONFIRM) {
            if (save(edit)) {
                atomic_store(&current, pack(edit));
                report(edit);
                open = 0;
            } else
                error = 1;
        } else if (down & (UP | DOWN))
            row = (row + (down & UP ? ROWS - 1 : 1)) % ROWS;
        else if (down & (LEFT | RIGHT)) {
            unsigned count = counts[row];
            *fields[row] = (*fields[row] + (down & LEFT ? count - 1 : 1)) % count;
        }
    }
    if (open && down && !(down & MINUS))
        fprintf(stderr, "[GRAPHICS] row %u value %u\n", row, *fields[row]);
    unsigned view = open ? 2u | row << ROW | pack(edit) << OPTIONS | error << ERROR_BIT : screen ? 1 : 0;
    if (view != atomic_load(&page))
        atomic_store(&page, view);
    if (open || drain) {
        memset(out + 2, 0, 18);
        drain = open || held;
    }
    return n;
}

// Small slanted block lettering, drawn only when the selection changes.
static const uint8_t font[][7] = {
    {14, 17, 17, 31, 17, 17, 17}, {30, 17, 17, 30, 17, 17, 30}, {15, 16, 16, 16, 16, 16, 15},
    {30, 17, 17, 17, 17, 17, 30}, {31, 16, 16, 30, 16, 16, 31}, {31, 16, 16, 30, 16, 16, 16},
    {15, 16, 16, 23, 17, 17, 15}, {17, 17, 17, 31, 17, 17, 17}, {31, 4, 4, 4, 4, 4, 31},
    {7, 2, 2, 2, 2, 18, 12},      {17, 18, 20, 24, 20, 18, 17}, {16, 16, 16, 16, 16, 16, 31},
    {17, 27, 21, 21, 17, 17, 17}, {17, 25, 25, 21, 19, 19, 17}, {14, 17, 17, 17, 17, 17, 14},
    {30, 17, 17, 30, 16, 16, 16}, {14, 17, 17, 17, 21, 18, 13}, {30, 17, 17, 30, 20, 18, 17},
    {15, 16, 16, 14, 1, 1, 30},   {31, 4, 4, 4, 4, 4, 4},       {17, 17, 17, 17, 17, 17, 14},
    {17, 17, 17, 17, 17, 10, 4},  {17, 17, 17, 21, 21, 21, 10}, {17, 17, 10, 4, 10, 17, 17},
    {17, 17, 10, 4, 4, 4, 4},     {31, 1, 2, 4, 8, 16, 31},     {14, 17, 19, 21, 25, 17, 14},
    {4, 12, 4, 4, 4, 4, 14},      {14, 17, 1, 2, 4, 8, 31},     {30, 1, 1, 14, 1, 1, 30},
    {2, 6, 10, 18, 31, 2, 2},     {31, 16, 30, 1, 1, 17, 14},   {14, 16, 16, 30, 17, 17, 14},
    {31, 1, 2, 4, 8, 8, 8},       {14, 17, 17, 14, 17, 17, 14}, {14, 17, 17, 15, 1, 1, 14},
    {0, 0, 0, 31, 0, 0, 0},       {2, 4, 8, 16, 8, 4, 2},       {8, 4, 2, 1, 2, 4, 8}};
static void box(uint32_t *p, int x, int y, int w, int h, uint32_t color)
{
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++)
            p[j * MENU_W + i] = color;
}
static void label(uint32_t *p, int x, int y, int scale, const char *s, uint32_t color)
{
    for (; *s; s++, x += 7 * scale) {
        if (*s == ' ')
            continue;
        int k = *s >= 'A' ? *s - 'A' : *s == '-' ? 36 : *s == '<' ? 37 : *s == '>' ? 38 : 26 + *s - '0';
        for (int j = 0; j < 7; j++)
            for (int i = 0; i < 5; i++)
                if (font[k][j] & (16 >> i))
                    box(p, x + i * scale + (6 - j) * scale / 5, y + j * scale, scale + 1, scale, color);
    }
}
unsigned graphics_menu(uint32_t *p)
{
    unsigned v = atomic_load(&page);
    if (!v || !p)
        return v;
    const uint32_t ink = 0xff291505, ice = 0xfff9dd79, white = 0xffffffff, gold = 0xff34deff;
    memset(p, 0, MENU_W * MENU_H * 4);
    if (v == 1) {
        box(p, 412, 0, 228, 42, 0xf0291505);
        box(p, 412, 0, 6, 42, gold);
        label(p, 429, 10, 3, "- GRAPHICS", white);
        return v;
    }
    Graphics g = unpack(v >> OPTIONS);
    const char *names[] = {"FILTERING", "SMAA",        "SSAO",           "RCAS",   "DYNAMIC RES",
                           "FSR 1",     "MOTION BLUR", "SOFT PARTICLES", "SHADOWS"};
    const char *af[] = {"OFF", "MIPMAPS", "2X AF", "4X AF", "8X AF"};
    const char *strength[] = {"OFF", "LOW", "MEDIUM", "HIGH"};
    const char *maps[] = {"128", "256", "512"};
    const char *values[] = {af[g.af],         g.smaa ? "1X" : "OFF",      g.ssao ? "HALF RES" : "OFF",
                            strength[g.rcas], g.dynamic ? "AUTO" : "OFF", g.fsr ? "EASU" : "OFF",
                            strength[g.blur], g.soft ? "ON" : "OFF",      maps[g.shadows]};
    const char *help[] = {"REDUCE DISTANT TEXTURE SHIMMER",
                          "SMOOTH JAGGED EDGES",
                          "ADD CONTACT SHADOWS",
                          "SHARPEN FINE DETAIL",
                          "ADAPT RACE RESOLUTION TO GPU LOAD",
                          g.dynamic ? "UPSCALE DYNAMIC RESOLUTION TO 720P" : "UPSCALE 540P TO 720P",
                          "BLUR SCENERY AND MOVING RIVALS",
                          "FADE SNOW SPRAY AT SURFACE EDGES",
                          "RIDER SHADOW MAP SIZE"};
    unsigned row = (v >> ROW) & 15;
    box(p, 0, 0, MENU_W, MENU_H, 0xf5291505);
    box(p, 0, 0, 640, 6, ice);
    label(p, 30, 23, 4, "GRAPHICS", white);
    label(p, 470, 34, 2, "OPTIONS", ice);
    for (unsigned i = 0; i < ROWS; i++) {
        int y = 70 + 49 * i;
        uint32_t col = i == row ? ink : white;
        box(p, 16, y, 608, 45, i == row ? gold : 0xff482e19);
        label(p, 34, y + 11, 3, names[i], col);
        label(p, 477 - 10 * strlen(values[i]), y + 11, 3, values[i], col);
        if (i == row) {
            label(p, 324, y + 11, 3, "<", ink);
            label(p, 585, y + 11, 3, ">", ink);
        }
    }
    label(p, 32, 524, 2, v & (1u << ERROR_BIT) ? "SAVE FAILED - CHECK SD CARD" : help[row],
          v & (1u << ERROR_BIT) ? gold : ice);
    box(p, 28, 559, 584, 2, ice);
    label(p, 32, 578, 2, labels ? "A SAVE" : "B SAVE", white);
    label(p, 460, 578, 2, labels ? "B CANCEL" : "A CANCEL", white);
    return v;
}
