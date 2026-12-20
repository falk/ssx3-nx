#pragma once
#include <stdint.h>

// Only early frames can use this much time. The GPU has already been
// submitted, and the next frame still needs time on the executor.
enum { PRESENT_LIMIT_US = 4000 };

// Deadlines are in the display-locked game clock. Carry sub-millisecond
// wake-up error forward instead of adding it to every frame. Never wait
// more than the chosen budget or try to catch up a missed refresh.
static inline int64_t present_delay(int64_t *deadline, int64_t now, int64_t budget)
{
    const int64_t period = 16666667;
    if (!now || !budget) {
        *deadline = 0;
        return 0;
    }
    int64_t delta = *deadline - now;
    if (!*deadline || delta > period / 2 || delta < -period / 2)
        delta = 0;
    if (delta > budget)
        delta = budget;
    if (delta < -300000)
        delta = -300000;
    *deadline = now + delta + period;
    return delta > 0 ? delta : 0;
}
