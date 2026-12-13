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
