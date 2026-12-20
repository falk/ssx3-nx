/*
 * vsync_clock.c -- the game's millisecond clock, locked to the display.
 *
 * SSX 3 runs one update per tick of its frame timer, a one-shot timer it
 * re-arms every 1000/60 ms from KeTickCount. KeTickCount came from the
 * performance counter, so the updates ran at exactly 60.000 Hz of the CPU's
 * crystal, while frames leave at the panel's or the TV's refresh, a slightly
 * different rate. The two drift past each other: every so often a refresh
 * gets no new update (a repeated frame) or two (a skipped one), and close to
 * the crossing it flickers between both for seconds -- judder at a steady
 * "60 FPS".
 *
 * Here KeTickCount's source (xbox_tick_clock in the toolkit) is a clock that
 * advances 1000/60 ms per display vsync. A thread timestamps every vsync
 * event and steers the clock's rate (within +-0.5%) so that its phase stays
 * fixed against the refresh: a phase-locked loop with a time constant of
 * about half a second. The frame timer's own error correction then lands
 * one update per refresh. The clock never runs backwards and never jumps:
 * between vsyncs it interpolates, and when vsyncs stop (sleep, HOME) it runs
 * on at the performance counter's rate and locks again afterwards.
 *
 * SSX3NX_VSYNC_CLOCK=0 keeps the plain performance counter.
 * SSX3NX_PACING_STATS=1 also logs the measured refresh and the lock.
 */
#if defined(__SWITCH__)
#include <switch.h>
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

extern long long (*volatile xbox_tick_clock)(void);

#define NOMINAL_NS (1e9 / 60.0)   /* the game's update period */
#define MAX_SLEW 0.005            /* rate within 1 +- this */
#define LOCK_FRAMES 32.0          /* phase error removed over about this many frames */
#define RELOCK_NS 20e6            /* larger phase errors restart the lock */

/* G(t) = g0 + (t - t0) * rate, published under a sequence lock. G is
 * continuous and rises at every update (the writer re-anchors at its own
 * time, after readers can no longer sample under the old line), and a reader
 * samples t inside the lock, so readers do not see G step back (short of the
 * counter read being reordered past the lock check, a sub-nanosecond error)
 * and the read path writes nothing shared. */
static _Atomic unsigned s_seq;
static long long s_t0, s_g0;
static double s_rate = 1.0;

/* The performance counter's clock (win32_compat.c QueryPerformanceCounter). */
static long long host_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static long long eval(long long t, long long t0, long long g0, double rate)
{
    return g0 + (long long)((double)(t - t0) * rate);
}

static long long vsync_clock_now(void)
{
    long long t, t0, g0;
    double rate;
    unsigned seq;
    do {
        seq = atomic_load_explicit(&s_seq, memory_order_acquire);
        t0 = s_t0;
        g0 = s_g0;
        rate = s_rate;
        t = host_ns();
        atomic_thread_fence(memory_order_acquire);
    } while ((seq & 1) || seq != atomic_load_explicit(&s_seq, memory_order_relaxed));
    return eval(t, t0, g0, rate);
}

/* The presenter uses the same refresh grid as KeTickCount. A missing
 * display event disables pacing until the clock has locked again. */
static _Atomic int s_tracking;
int64_t nx_present_clock_ns(void)
{
    return atomic_load_explicit(&s_tracking, memory_order_acquire) ? vsync_clock_now() : 0;
}

/* Continue the clock from now at a new rate. Only the vsync thread writes. */
static void publish(double rate)
{
    unsigned seq = atomic_load_explicit(&s_seq, memory_order_relaxed);
    atomic_store_explicit(&s_seq, seq + 1, memory_order_relaxed);
    atomic_thread_fence(memory_order_seq_cst);
    long long t = host_ns();
    s_g0 = eval(t, s_t0, s_g0, s_rate);
    s_t0 = t;
    s_rate = rate;
    atomic_store_explicit(&s_seq, seq + 2, memory_order_release);
}

static void vsync_thread(void *arg)
{
    Event *vsync = arg;
    const char *e = getenv("SSX3NX_PACING_STATS");
    int stats = e && atoi(e);
    double period = NOMINAL_NS;  /* measured refresh, host ns */
    double ref = 0;              /* guest time the next lock grid starts from */
    long long last = 0, count = 0;
    unsigned frames = 0;
    double err_max = 0;
    for (;;) {
        Result rc = eventWait(vsync, 100000000ULL);
        long long t = host_ns();
        if (R_FAILED(rc)) {
            /* No vsyncs (sleep, a display change): free-run until they return. */
            if (last)
                publish(1.0);
            atomic_store_explicit(&s_tracking, 0, memory_order_release);
            last = 0;
            continue;
        }
        double g = (double)eval(t, s_t0, s_g0, s_rate);
        long long n = 1;
        if (last) {
            double dt = (double)(t - last);
            n = llround(dt / period);
            if (n < 1)
                n = 1;
            /* A missed vsync counts as two; only clean intervals refine the period. */
            if (n == 1 && fabs(dt - period) < 2e6)
                period += (dt - period) / 64.0;
        }
        if (!last || n > 6) {
            count = 0;
            ref = g;
        } else
            count += n;
        last = t;
        double err = g - (ref + (double)count * NOMINAL_NS);
        if (fabs(err) > RELOCK_NS) {
            count = 0;
            ref = g;
            err = 0;
        }
        /* Over the next refresh, advance one update period less a share of the error. */
        double rate = (NOMINAL_NS - err / LOCK_FRAMES) / period;
        if (rate < 1.0 - MAX_SLEW)
            rate = 1.0 - MAX_SLEW;
        if (rate > 1.0 + MAX_SLEW)
            rate = 1.0 + MAX_SLEW;
        publish(rate);
        atomic_store_explicit(&s_tracking, count >= 2, memory_order_release);
        if (fabs(err) > err_max)
            err_max = fabs(err);
        if (stats && ++frames == 600) {
            fprintf(stderr, "[VSYNC] display %.3f Hz, game clock rate %+.0f ppm, phase error <= %.0f us\n",
                    1e9 / period, (rate - 1.0) * 1e6, err_max / 1e3);
            frames = 0;
            err_max = 0;
        }
    }
}

/* libnx's default window (display/default_window.c), defined here so the
 * display it opens can also give its vsync event: a process may open the
 * "Default" display once (a second viOpenDefaultDisplay returns 0x1272,
 * AlreadyOpened, on hardware). Defining all three symbols keeps the
 * linker from pulling libnx's copy. */
static ViDisplay s_display;
static ViLayer s_layer;
static NWindow s_window;

NWindow *nwindowGetDefault(void)
{
    return &s_window;
}

void __nx_win_init(void)
{
    Result rc = viInitialize(ViServiceType_Default);
    if (R_SUCCEEDED(rc)) {
        rc = viOpenDefaultDisplay(&s_display);
        if (R_SUCCEEDED(rc)) {
            rc = viCreateLayer(&s_display, &s_layer);
            if (R_SUCCEEDED(rc)) {
                rc = viSetLayerScalingMode(&s_layer, ViScalingMode_FitToLayer);
                if (R_SUCCEEDED(rc)) {
                    rc = nwindowCreateFromLayer(&s_window, &s_layer);
                    if (R_SUCCEEDED(rc))
                        nwindowSetDimensions(&s_window, 1280, 720);
                }
                if (R_FAILED(rc))
                    viCloseLayer(&s_layer);
            }
            if (R_FAILED(rc))
                viCloseDisplay(&s_display);
        }
        if (R_FAILED(rc))
            viExit();
    }
    if (R_FAILED(rc))
        diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_BadGfxInit));
}

void __nx_win_exit(void)
{
    nwindowClose(&s_window);
    viCloseLayer(&s_layer);
    viCloseDisplay(&s_display);
    viExit();
}

void nx_vsync_clock_start(void)
{
    static Event vsync;
    static Thread thread;
    const char *e = getenv("SSX3NX_VSYNC_CLOCK");
    if (e && e[0] == '0')
        return;
    Result rc = MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    if (s_display.initialized)
        rc = viGetDisplayVsyncEvent(&s_display, &vsync);
    if (R_FAILED(rc)) {
        printf("[VSYNC] no display vsync event (0x%X): game clock left on the CPU counter\n", rc);
        return;
    }
    s_t0 = s_g0 = host_ns();
    /* The top host priority, like the kernel timer and KeTickCount threads:
     * a late wake shows up as phase noise. Any core. */
    if (R_FAILED(threadCreate(&thread, vsync_thread, &vsync, NULL, 0x4000, 0x2B, -2)) ||
        R_FAILED(threadStart(&thread))) {
        printf("[VSYNC] no thread: game clock left on the CPU counter\n");
        return;
    }
    xbox_tick_clock = vsync_clock_now;
    printf("[VSYNC] game clock locked to the display refresh (SSX3NX_VSYNC_CLOCK=0: off)\n");
}
#endif
