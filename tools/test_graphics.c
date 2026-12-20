/* Host test: cc -std=c11 tools/test_graphics.c src/deko/graphics.c -o /tmp/test_graphics
 * Run in an empty temporary directory. */
#include "../src/deko/graphics.h"
#include "../src/deko/resolution.h"
#include "../src/deko/pacing.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int screen;
static unsigned buttons;
static uint32_t pixels[MENU_W * MENU_H];
enum { UP = 1, DOWN = 2, LEFT = 4, RIGHT = 8, MINUS = 32, A = 256, B = 512 };
const char *nx_exe_dir(void)
{
    return ".";
}
int ssx3_GraphicsScreen(void)
{
    return screen;
}

int __real_usb_gamepad_report(int pad, uint8_t *out, int max)
{
    assert(max == 20 && pad == 0);
    memset(out, 0, 20);
    out[1] = 20;
    out[2] = buttons;
    out[4] = (buttons & A) ? 255 : 0;
    out[5] = (buttons & B) ? 255 : 0;
    return 20;
}
extern int __wrap_usb_gamepad_report(int, uint8_t *, int);

static unsigned poll(unsigned b)
{
    uint8_t report[20];
    buttons = b;
    assert(__wrap_usb_gamepad_report(0, report, 20) == 20);
    graphics_menu(pixels);
    return report[2] | (report[4] ? A : 0) | (report[5] ? B : 0);
}
static void press(unsigned b)
{
    assert(!poll(b));
    assert(!poll(b));
    assert(!poll(0));
}
static void check(unsigned af, unsigned smaa, unsigned ssao, unsigned rcas)
{
    Graphics g = graphics_current();
    assert(g.af == af && g.smaa == smaa && g.ssao == ssao && g.rcas == rcas);
}

static void check_defaults(void)
{
    graphics_init();
    check(3, 0, 0, 2);
    Graphics g = graphics_current();
    assert(!g.dynamic && !g.fsr && g.blur == 1 && g.soft && g.shadows == 1);
}

int main(void)
{
    int64_t deadline = 0;
    assert(!present_delay(&deadline, 1000000000, 2500000));
    assert(present_delay(&deadline, 1010000000, 2500000) == 2500000);
    int64_t target = deadline;
    assert(!present_delay(&deadline, target + 200000, 2500000));
    assert(deadline == target + 16666667);
    target = deadline;
    assert(!present_delay(&deadline, target + 2000000, 2500000));
    assert(deadline == target + 2000000 - 300000 + 16666667);
    assert(!present_delay(&deadline, 2000000000, 2500000));
    assert(deadline == 2016666667);
    assert(!present_delay(&deadline, 2015000000, 0) && !deadline);
    assert(!present_delay(&deadline, 2015000000, 2500000));
    assert(!present_delay(&deadline, 0, 2500000) && !deadline);
    const int64_t limit = PRESENT_LIMIT_US * 1000;
    assert(!present_delay(&deadline, 3000000000LL, limit));
    assert(present_delay(&deadline, 3010000000LL, limit) == limit);
    assert(present_delay(&deadline, deadline - 3200000, limit) == 3200000);
    assert(!present_delay(&deadline, deadline + 10000000, limit));
    check_defaults();
    FILE *f = fopen("graphics.cfg", "wx");
    assert(f);
    fputs("v1 4 1 1 99", f);
    fclose(f);
    check_defaults();
    f = fopen("graphics.cfg", "w");
    assert(f);
    fputs("v2 0 0 0 0 0 0 0 0 0", f);
    fclose(f);
    graphics_init();
    check(0, 0, 0, 0);
    assert(poll(MINUS) == MINUS);
    assert(!graphics_menu(NULL));
    screen = 1;
    poll(0);
    assert(graphics_menu(NULL) == 1);
    press(MINUS);
    assert(graphics_menu(NULL) > 1);
    press(LEFT);
    press(DOWN);
    press(RIGHT);
    press(DOWN);
    press(RIGHT);
    press(DOWN);
    press(LEFT);
    for (int i = 0; i < 5; i++) {
        press(DOWN);
        press(RIGHT);
    }
    check(0, 0, 0, 0);
    press(A);
    check(4, 1, 1, 3);
    graphics_init();
    check(4, 1, 1, 3);
    Graphics saved = graphics_current();
    assert(saved.dynamic && saved.fsr && saved.blur == 1 && saved.soft && saved.shadows == 1);
    assert(poll(A) == A);
    screen = 2;
    poll(0);
    press(MINUS);
    press(RIGHT);
    press(UP);
    press(RIGHT);
    press(B);
    check(4, 1, 1, 3);
    press(MINUS);
    for (int i = 0; i < 9; i++) {
        for (int j = 0; j < 5; j++)
            press(RIGHT);
        press(DOWN);
    }
    screen = 0;
    poll(0);
    assert(!graphics_menu(NULL));
    check(4, 1, 1, 3);
    f = fopen("graphics.cfg", "w");
    assert(f);
    fputs("v1 4 1 0 2", f);
    fclose(f);
    graphics_init();
    check(3, 1, 0, 2);
    Graphics legacy = graphics_current();
    assert(!legacy.dynamic && !legacy.fsr && legacy.blur == 1 && legacy.soft && legacy.shadows == 1);
    assert(!remove("graphics.cfg"));
    Resolution r = {0};
    for (unsigned level = 0; level < SCALE_COUNT; level++) {
        for (int i = 0; i < 3; i++)
            resolution_sample(&r, level, 18000000);
        assert(r.level == level);
        resolution_sample(&r, level, 18000000);
    }
    assert(r.level == SCALE_COUNT - 1);
    for (int i = 0; i < 150; i++)
        resolution_sample(&r, 0, 6000000);
    assert(r.level == SCALE_COUNT - 1);
    for (int i = 0; i < 90; i++)
        resolution_sample(&r, r.level, 8000000);
    assert(r.level == SCALE_COUNT - 2);
    return 0;
}
