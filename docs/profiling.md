# Profiling SSX 3 on Switch Lite

Use the PAL build from [the build guide](building.md). The run below opens
Metro-City through the menus and ends 90 seconds after startup. Set
`SWITCH` to the console's IP address. This example assumes a separate
`sdmc:/switch/ssx3nx60/` test installation containing your own `game/`
folder. Change the directory in both paths if your test install differs.

Open the Homebrew Menu with full application memory and press Y for the
netloader. The development file name leaves the installed NRO in place.

```bash
mkdir -p build/bench
out=dist/switch/ssx3nx
nxlink -a "$SWITCH" -s -p ssx3nx60/SSX3NX-dev.nro "$out/SSX3NX.nro" --args \
    RECOMP_AUTONAV=race,event=1 RECOMP_SKIP_INTRO=1 SSX3NX_BENCH_SECONDS=90 \
    XBOX_SHOW_FPS=1 SSX3NX_SPLIT_STATS=1 SSX3NX_PACING_STATS=1 \
    RECOMP_VKR_STATS=1 >build/bench/race.txt 2>&1
python3 tools/frame_pacing.py --race --headroom build/bench/race.txt
python3 tools/frame_pacing.py --race --min-draws 900 build/bench/race.txt
```

Check the clock lines and settings before comparing runs. The test profile
uses handheld 720p, deko3d, CPU 1020 MHz, GPU 384 MHz and memory 1331 MHz.
Switch uses the original Xbox draw distance, even with older settings files.
For fixed 720p, pass both `SSX3NX_DRS=0` and `SSX3NX_FSR=0`. Use `1` for
both to test automatic scaling with FSR. Check the initial `[GRAPHICS]` line
for the active settings and subsequent lines for scene heights. The HUD
and output stay at 720p. Keep the remaining settings and route identical.

Use Metro-City as the primary stress test. Check Snow Jam with
`RECOMP_AUTONAV=race` for 150 seconds and Happiness with
`RECOMP_AUTONAV=race,event=2`. Record each run separately.
Autonav starts a race through the menus. The rider and other racers can
take different paths, so repeat runs before attributing small changes to code.

For Metro-City, aim for 60 FPS with update plus render p90 below 14 ms,
GPU scene peak below 13 ms and zero present intervals of 25 ms or longer.
Apply those targets to the full race window. For a closer comparison,
run both builds with draw tracing and compare the intervals at 900 or
more draws. Even at equal draw counts, geometry and shader costs can vary.

## SDK graphics benchmarks on Switch Lite

The same Release build with the changes in `ce3ff47` ran all three races at
1020/384/1331 MHz with the display clock active and a 4 ms early presentation
limit. The tests used 4× AF, medium RCAS, low motion blur, soft particles
and 256-pixel shadows. SMAA and SSAO were off. Snow Jam ran for 150 seconds
and Metro-City for 90 seconds, including startup. Each row covers one run
and uses the full `--race` window of CPU present intervals.

| Course and mode | Intervals | FPS | p95 ms | p99 ms | Worst ms | Over 20 ms |
|---|---:|---:|---:|---:|---:|---:|
| Snow Jam, native | 7,680 | 59.996 | 16.757 | 16.931 | 18.511 | 0 |
| Metro-City, native | 4,080 | 59.821 | 17.076 | 18.136 | 20.591 | 2 |
| Metro-City, automatic | 4,080 | 59.649 | 17.553 | 18.310 | 19.853 | 0 |

Every periodic scene sample in the native runs was 720p. Both long intervals
on Metro-City came in the first five seconds of the measured window. With
dynamic resolution and FSR enabled, Metro-City sampled 720p three times,
630p 13 times, 540p 51 times and 450p twice. These are snapshots taken
roughly once per second.

The automatic run averaged 799 incoming draws per frame versus 460 in the
native run. The two routes put different loads on the renderer, so this
comparison cannot isolate the cost of scaling. Across all three runs the
renderer merged 36–39% of incoming draws and reported no failed raw vertex
uploads. None of the recorded intervals reached 25 ms. These measurements
do not establish a locked 60 FPS at scanout.

## Metro-City with native 720p by default

The renderer now reuses the HUD test for the scene boundary. When the
test has already routed all draws with W equal to 1 to the CPU path,
the remaining world draws can skip a second position calculation.
With HUD anchoring disabled, the original scene check still runs.

Two 90-second Release runs used the same handheld clocks and effects as
above, without resolution overrides. The busy subset uses the same
`--race` window filtered with `--min-draws 900`.

| Run | Intervals | FPS | p95 ms | p99 ms | Worst ms | Over 20 ms | Busy intervals | Busy FPS |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Previous native | 4,080 | 59.821 | 17.076 | 18.136 | 20.591 | 2 | 432 | 58.719 |
| Native default 1 | 4,080 | 59.979 | 16.810 | 17.334 | 18.961 | 0 | 883 | 59.871 |
| Native default 2 | 4,080 | 59.992 | 16.751 | 16.967 | 18.447 | 0 | 441 | 59.852 |

All 139 periodic scene samples across the two new runs were 720p.
Update plus render p90 was 15.0 and 15.2 ms. GPU peaks were 15.27
and 15.35 ms. The two runs averaged 617 and 456 incoming draws per
frame. Both improved on the previous busy sample, though the routes
varied and some CPU present intervals still exceeded 16.67 ms.

## Metro-City CPU headroom

The SDK Release build uses GCC link-time optimization across the pushbuffer
walker, method dispatcher and vertex interpreter. The HUD and rider motion
tests share the first vertex result within a draw. A Python pass after guest
generation specializes fixed RAM addresses and simple stack accesses.

For the opening, skip the first partial `[SPLIT]` window after
`briefing: a:200`, then use the next 12 windows. Multiply each update
and render average by its count, add both totals and divide by the total
number of renders. The wait column is the summed `[LOCKWAIT]` time at
`001F261F` per render, already included in the CPU time. The remaining
columns cover the full `--race` window at native 720p and handheld clocks.

| Release run | Opening CPU ms | Wait ms | CPU p90 ms | FPS | p99 ms | Worst ms | Over 20 ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| cf097eb 1 | 15.08 | 0.835 | 15.0 | 59.979 | 17.334 | 18.961 | 0 |
| cf097eb 2 | 15.40 | 1.329 | 15.2 | 59.992 | 16.967 | 18.447 | 0 |
| Optimized 1 | 13.54 | 0.005 | 13.4 | 60.008 | 16.801 | 17.140 | 0 |
| Optimized 2 | 13.61 | 0.005 | 13.4 | 60.008 | 16.813 | 17.874 | 0 |

The two optimized runs averaged 458 and 455 incoming draws per frame,
close to the second baseline (456). The first baseline averaged 617.
Both optimized runs had 4,140 CPU present intervals. GPU scene peaks
were 15.67 and 15.60 ms. The opening CPU margin grew to about 3.1 ms,
but GPU time can still approach the 16.67 ms budget.

An earlier experiment also specialized dynamic pointers. One route
averaged 771 draws and reached 23.081 ms. That build lacked kernel
link-time optimization. Neither final run repeated that workload.
These runs measure the combined changes and cannot isolate a single
optimization or guarantee scanout timing on every route.

## Reading the results

- `[PACE]` measures intervals between CPU presents. The analysis starts after
  the briefing and drops the first block, which can include menu frames.
  FPS is total intervals divided by elapsed time. Inspect p95, p99 and the
  number of intervals of at least 25 ms to see drops hidden by the mean.
- `[SPLIT]` reports game-thread update and render time per frame. A 60 Hz
  frame has 16.67 ms for both and any other work on that thread.
- `[DEKO]` measures the GPU scene before the final presentation pass.
  CPU and GPU work can overlap.
- `[LOCKWAIT]` reports time spent waiting for graphics buffers.

With `--race --headroom`, the tool uses the split and GPU summaries logged
after the briefing. It reports the 90th percentile of the roughly one-second
update plus render averages. The remaining CPU budget must cover all other
game-thread work. GPU mean gives each reporting window equal weight. The
peak is the largest individual scene time. Window summaries cannot be
sliced with `--frames` or `--skip`.

## Draw batching

The Switch renderer combines adjacent draws that share the same state and
shader constants. It preserves the order of the original geometry. A
primitive restart separates triangle strips. Raw vertex inputs get their
own table per draw, selected by the upper six bits of each batched index.

Use `--headroom` to compare incoming draws with GPU submissions in the same
run. The first draw in each batch counts as a submission. The `merged`
counter tracks additional draws folded into those submissions. The FPS
overlay still counts the game's original draws. For comparisons use
`SSX3NX_BATCH=0` to disable batching, `SSX3NX_BATCH=2` for small unpacked
draws only, or the default `SSX3NX_BATCH=1` for both paths.

The `[DRAWS]` prefix pairs each CPU present interval with the incoming
draw count for the frame that ends it. The second command selects frames
with at least 900 draws, even when detailed renderer timing is disabled.
FPS for this subset is the reciprocal of its mean interval. The selected
frames can be scattered across the race. Check the sample count before
comparing runs. Older logs support the full race report only.

## Sampling functions

Copy the **matching** `$out/SSX3NX.sym` to
`sdmc:/switch/ssx3nx60/SSX3NX-dev.sym`. Append the following arguments to
the nxlink command before the output redirection and use a separate log.

```sh
SSX3NX_GUEST_PROF=1 SSX3NX_GUEST_PROF_SEC=30 SSX3NX_SYM=sdmc:/switch/ssx3nx60/SSX3NX-dev.sym
```

The sampler pauses the game thread at 500 Hz. Compare sampled runs with
each other and disable sampling for the final measurement. Each `[GPROF]`
report lists self time split between update and render. SDK builds use
an explicit CPU context. The legacy x25 stack walk applies only to
register-pinned builds. The SDK guest has 20,799 mapped entries at the
current pin.

To check the ARM64 helpers locally, install qemu-aarch64 and run the
following after generating the game sources. Set `TK` and `SDK` to the
platform toolkit and XboxXBERecomp checkouts respectively.

```bash
TK="$TK" SDK="$SDK" python3 tools/arm64/check.py
```

## Metro-City call paths and visibility checks

A temporary profiling build based on `697f070` recorded 3,100 game frames
and 54,788 ARM64 stack samples on the Lite at 1020/384/1331 MHz. The sampler
walked frame records from X29 while the thread was paused, checked stack
bounds and resolved return addresses against the matching ELF. Tail calls
and omitted frame records can hide callers. It sampled the game thread
with a jittered delay and EXEC every fourth cycle. Counters and thread
ticks were buffered until capture ended. Dumping that buffer disturbs
pacing, so exclude the profiling builds from FPS comparisons.

The first 120 frames are excluded below. Draws count calls to the guest
indexed submission entry (00231470), before merging. Update and render are
elapsed milliseconds per render. Game and EXEC are concurrent CPU times
from thread ticks between successive render ends. They overlap and EXEC
may be processing an earlier frame.

| Indexed draws | Frames | Update | Render | Game CPU | EXEC CPU | Texture binds | Stream calls |
|---|---:|---:|---:|---:|---:|---:|---:|
| 1–349 | 665 | 3.63 | 5.56 | 9.13 | 8.36 | 678 | 361 |
| 350–649 | 530 | 3.83 | 7.72 | 11.44 | 10.28 | 1,580 | 874 |
| 650–899 | 1,532 | 3.91 | 10.73 | 14.47 | 13.69 | 2,567 | 1,375 |
| 900+ | 253 | 4.33 | 12.27 | 16.44 | 15.16 | 3,231 | 1,751 |

In the last row, render CPU time was 12.08 ms. The frame-level p90 of
update plus render was 17.46 ms. This percentile differs from the p90 of
one-second averages printed by `frame_pacing.py`.

### Reading the call chains

Ghidra's PAL decompilation shows 001F3020 preparing the frame and calling
001F26A0, which enters 001EE540. The queue walker calls 001EE440 to
apply a material and draw each linked entry. Among 2,197 busy render
samples, 61.0% included 001F3020, 50.8% included 001EE540, and 48.2%
included 001EE440. These paths nest. Terrain submission (001F95F0)
accounted for 16.0% including callees and only 5.6% directly. Frame
setup (001F1F20), which locks the rotating buffers, appeared in 0.2%.

On EXEC, 16.8% of 772 busy samples landed in `nv2a_pb_exec_method`,
9.3% in `nv2a_pb_run` and 3.4% in `nv2a_pb_exec_bulk`. Sleep samples
fell from 46.0% in the lightest group to 7.1% in the busiest.

### Measured change

Six visibility visitors used the C register bank to check list capacity,
then re-entered the SDK through `ssx_guest`. They now call the shared
capacity predicate with the live renderer or visitor address and continue
in the current SDK context. All six retain the guest's two-argument
return and the C port's overflow behavior.

In the 650–899 bucket a follow-up trace covered 711 frames and counted
885 direct visitor checks per frame. Approximate calls to `ssx_guest`
fell from 1,072 to 210 per frame across the two races. The workload
varies by route. To estimate the saving separately, a third build
alternated the two paths in randomized ABBA or BAAB groups within one
race, without stack sampling. After dropping the first group overlapping
the briefing, 1,009 groups averaged 8.595 ms before and 8.275 ms after.
Savings were 0.323 ms in ABBA order and 0.316 ms in BAAB order. The
141 groups averaging at least 11 ms across both paths saved 0.467 ms.

The final run without sampling averaged 60.004 FPS over 3,960 intervals.
The 429 intervals with 900+ incoming draws averaged 59.973 FPS. The p90 of
one-second update plus render averages was 13.9 ms and the GPU scene
peak was 11.71 ms. No interval reached 25 ms. This route averaged 453
incoming draws per frame, so it provides limited evidence about sustained
heavy scenes. Use the paired timings above to attribute the speedup.

## Metro-City state traffic

A temporary scanner based on `b8065eb` counted subchannel-zero methods in
60-flip windows. Five windows averaged at least 900 nonzero BEGIN commands
per flip. In these 300 frames the scanner counted about 20,881 packets per
frame, including 8,190 single-word packets. It omitted methods seen fewer
than 100 times per window and payloads outside the contiguous scan range.
BEGIN counts and guest indexed draws measure different stages.

| Starting method | Packets/frame | Payload words/frame |
|---|---:|---:|
| Vertex constant data (0B80) | 2,748 | 36,698 |
| Constant load index (1EA4) | 1,959 | 1,959 |
| Vertex stream offsets (1720) | 946 | 11,333 |
| Vertex formats (1760) | 946 | 15,129 |

For 902 format packets per frame every word matched the last observed
write to its register within the window. Only 273 stream offset packets
matched in full. Constant uploads advance a destination cursor, so equal
payloads alone cannot establish that an upload is redundant.

Two experiments measured EXEC thread ticks between flips. A shortcut in
the scanner for common packet headers cost 0.084 ms per flip. A second
version compared full format blocks and moved common scalar methods out
of the large dispatcher. Across 837 four-frame groups the apparent
saving was 0.039 ms, with +0.239 ms in ABBA order and −0.177 ms in BAAB
order. Neither experiment justified a change to the executor. These
measurements include scheduling effects and work from adjacent frames.

The PAL decompile of 001F95F0 shows eight immediate attribute writes per
terrain patch. The SDK now passes live registers to the existing packet
builder (002317B0). The null layout path in 00232FC0 updates timestamps,
stream references and dirty flags without crossing the register bridge.
It checks all buffers first so the translation can still perform a final
release or yield. Both paths preserve the command stream. The two shader
copies at 0023223B and 00232301 use a contiguous copy for disjoint RAM
ranges and retain guest ordering for overlap, including high RAM aliases.

Within one race, a prototype of the attribute and release paths saved
0.242 ms per render across 641 randomized four-frame groups. The shader
copy experiment averaged 0.122 ms saved in a separate race, with a large
difference between test orders. The combined test below is the estimate
for the retained changes. It used the original executor and buffered
timings in batches of 31 groups. The first batch after the briefing was
excluded to avoid mixing in earlier frames.

| Render time | Groups | Original (ms) | Optimized (ms) | Saved (ms) |
|---|---:|---:|---:|---:|
| All | 837 | 8.660 | 8.365 | 0.295 |
| ABBA | 442 | 8.693 | 8.403 | 0.290 |
| BAAB | 395 | 8.623 | 8.321 | 0.302 |
| Group mean ≥11 ms | 38 | 11.407 | 11.065 | 0.341 |

A is the original path and B is the optimized path. The last row selects
by mean elapsed render time across all four frames. Its sample is small
and can include scheduling delays. The estimates cover the game thread
only. They do not measure an improvement in EXEC or GPU time.

The standard build on the Lite averaged 59.970 FPS over 3,900 Metro
intervals. The 1,862 intervals with at least 900 incoming draws ran
at 59.913 FPS with p99 20.426 ms. One interval reached 25 ms in the full
race (25.979 ms). Across the run, the p90 of one-second update plus render
averages was 15.1 ms, leaving 1.6 ms at 60 FPS by that measure. GPU scene
time averaged 7.10 ms and peaked at 11.89 ms. The route averaged 776
incoming draws and 498 submitted draws per frame, so the earlier 453-draw
run is unsuitable as a direct timing baseline.

## Whole terrain draws on Metro-City

Ghidra's PAL 001F95F0 has a common four-stream path that binds a swizzled
texture, disables stage one and draws a single opaque strip. Its state
flush (002381C0 → 00238140) can call 0023DCA0 and 00236CF0. With a pixel
shader bound the first returns immediately. The second selects a stage
program from the shader and texture keys. The shortcut covers this case
only. Fading patches can draw twice, with blend changes between passes.

The game now puts one owned record in the ring for an eligible strip.
The bulk handler consumes that record in order, applies the state and
calls the existing primitive renderer. The record carries copies of the
indices and immediate values. Guest buffer references and timestamps
still change on the game thread. The executor receives the same draws
and the downstream renderer can still merge them.

A temporary verification build saved the candidate state, restored the
inputs and ran the original code on the same patch. It checked the
attributes, stream offsets and formats, texture and stage commands,
constant, indices, MMX tail and tracked resource changes. The first
510,000 eligible patches had zero mismatches. This checked the producer
before moving the record into the existing bulk handler. It did not
compare rendered pixels.

### Paired results

Both tests used the Switch Lite and the SDK build based on `74b1d7f`.
A temporary frame ID in the ring matched the game render to the EXEC
flip. A was the ordinary packet path and B used one record. After 124
warmup renders, both races had 831 complete randomized ABBA or BAAB
groups. The builds collected thread ticks and elapsed render time in
memory and logged them after the measured frames. EXEC time spans flips
and includes other commands. The two CPU columns overlap.

| Path and sample | Groups | Bypassed strips per B frame | Game render CPU A → B | EXEC CPU A → B | Elapsed render A → B |
|---|---:|---:|---:|---:|---:|
| Prototype with scanner hook | 831 | 379 | 9.062 → 8.751 | 13.378 → 12.617 | 9.253 → 8.957 |
| Retained bulk handler | 831 | 292 | 7.524 → 7.293 | 11.341 → 10.790 | 7.605 → 7.374 |
| Bulk handler, ≥300 bypassed strips | 456 | 422 | 9.411 → 9.080 | 13.495 → 12.706 | 9.520 → 9.180 |

Times are milliseconds per frame. Compare A and B within each row.
Routes differed between runs. On the retained path game CPU savings
were 0.254 ms in ABBA order and 0.205 ms in BAAB order. EXEC savings
were 0.691 and 0.395 ms respectively. Both orders improved, though
the magnitude on EXEC depends on frame order. Only 16 groups in that
race averaged at least 11 ms of elapsed render time. The 300-strip
row selects by bypass volume, independent of total frame draw count.

The standard build averaged 60.000 FPS across 4,020 intervals. The
591 intervals with at least 900 incoming draws ran at 60.004 FPS
with p99 21.846 ms. The longest interval in the race was 24.813 ms.
The p90 of one-second update plus render averages was 13.7 ms, leaving
3.0 ms by that measure. GPU scene time peaked at 11.64 ms. This route
averaged 578 incoming draws per frame versus 776 in the earlier run, so
the change in headroom cannot be attributed to the bypass alone.

## Metro-City present cadence

Temporary Switch Lite builds based on `440418b` recorded the game update,
render, executor flip entry, image acquisition, queue submission and latest
display VSYNC event. The trace buffered records in memory until the end of
the sample. It excluded the first 129 game renders. A second build used a
GPU timestamp after the display pass, read back after the existing frame
fence. It sampled the GPU and host clocks together every 300 frames.

The first capture covered 2,181 presents. For the 35 intervals of at least
20 ms, the mean gap between entries to the renderer's flip function was
22.20 ms. The corresponding gap between returns was 22.19 ms. Across the
capture, image acquisition averaged 0.226 ms (max 0.555 ms), and submission
averaged 0.271 ms. EXEC used 11.62 ms of CPU per flip overall and 11.77 ms
during the long intervals. The display queue reported two pending buffers
throughout this run, with one observed VSYNC event per present interval.

The once-per-second update and lock reports coincided with 34 of those
35 long intervals. In a separate capture with GPU timestamps, 30 of 32
long intervals coincided with the reports. The latest GPU completion
relative to a 60 Hz grid was also a report frame. These timings describe
CPU and GPU work. Neither a VSYNC event nor queue depth identifies the
image the panel actually scanned out.

With two swapchain images, GPU completion intervals were steadier but
the mean delay from CPU present return to GPU completion grew from 7.8
to 14.1 ms in two runs averaging 557 and 552 incoming draws respectively.
The two-image run still had 36 CPU intervals of at least 20 ms, all on
report frames. The runs started at different VSYNC phases. Keep the
three-image swapchain and avoid adding a second frame limiter.

### Cost of the profiling output

The game thread writes the update and lock reports between update and
render. In an ABBA comparison within one race, B formatted both lines in
memory and wrote them together. The timings below cover only the frames
that emitted reports. The timer around the report included the flush.

| nxlink output | Reports | Mean cost | Maximum cost | Mean CPU present interval |
|---|---:|---:|---:|---:|
| Separate writes | 18 | 5.338 ms | 7.320 ms | 21.591 ms |
| Combined write | 18 | 0.344 ms | 0.868 ms | 17.203 ms |

The combined report spent an average of 0.055 ms formatting the text.
The change affects runs with split statistics enabled. For a pacing-only
control, leave `SSX3NX_PACING_STATS=1` enabled and set
`SSX3NX_SPLIT_STATS=0`. That control omits the update and render
summaries needed by `--headroom`.

The standard build with the combined write and all benchmark reports
enabled averaged 60.000 FPS. Both races covered 4,020 present intervals.
Compared with the preceding terrain run, p99 fell from 21.354 to
18.566 ms, the worst interval fell from 24.813 to 20.157 ms and the
number reaching 20 ms fell from 60 to 2. At 900 or more incoming draws,
p99 was 18.631 ms across 841 frames. Update plus render p90 was 14.1 ms
and the GPU scene peaked at 11.94 ms. The two routes averaged 578 and
595 incoming draws respectively. Use the paired measurements to
attribute the reporting cost.
