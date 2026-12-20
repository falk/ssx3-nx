#pragma once
#include <stdint.h>

// 16:9 scene sizes. The HUD and swapchain stay at 1280x720.
static const unsigned scene_height[] = {720, 630, 540, 450};
enum { SCALE_COUNT = sizeof scene_height / sizeof *scene_height };

typedef struct {
    unsigned level, over, under;
    uint64_t window;
} Resolution;

// Measurements arrive three frames late. Reject old sizes, demand repeated
// pressure, and leave enough margin for the next larger pixel count.
static inline void resolution_sample(Resolution *r, unsigned measured, uint64_t ns)
{
    if (r->level != measured || !ns)
        return;
    r->over = ns > 14300000 ? r->over + 1 : 0;
    if (r->over >= 4 && r->level + 1 < SCALE_COUNT) {
        *r = (Resolution){.level = r->level + 1};
        return;
    }
    // A single busy frame shouldn't hold a whole run at the lowest size.
    // The full-resolution upscaler and HUD are fixed costs at reduced sizes.
    if (r->level) {
        r->window += ns;
        if (++r->under == 90) {
            uint64_t limit = r->level == SCALE_COUNT-1 ? 12400000 : 11500000;
            if (r->window < limit*90)
                r->level--;
            r->under = r->over = 0;
            r->window = 0;
        }
    }
}
