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
Draw distance is 0.85 with a dynamic minimum of 0.5. MSAA is 1x and HD
textures are off. Keep the rest of the settings and the route identical.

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
fell from 46.0% in the lightest group to 7.1% in the busiest. A good
next experiment is to count successive stream, texture and constant
packets by method and measure how often they repeat unchanged between
draws. Check both producer and executor costs. Equal data can still
carry reference, fence or draw side effects.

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
The 429 intervals in 900+ draw windows averaged 59.973 FPS. The p90 of
one-second update plus render averages was 13.9 ms and the GPU scene
peak was 11.71 ms. No interval reached 25 ms. This route averaged 453
incoming draws per frame, so it provides limited evidence about sustained
heavy scenes. Use the paired timings above to attribute the speedup.
