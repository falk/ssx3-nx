# SSX3NX with XboxXBERecomp

Native Linux Switch builds on this branch use [falk/XboxXBERecomp](https://github.com/falk/XboxXBERecomp)
at the revision in `tools/xbe/sdk.rev`. The build also accepts the local SDK
revision `9f20c9a`, verified to produce identical guest code and bindings.
Install devkitPro as described in
[building.md](../../docs/building.md), Clang, CMake, Ninja and Python 3.
Run the usual platform setup for the patched xboxrecomp toolkit. Set
`DEVKITPRO` to the installed toolchain and build from the repository root.

```sh
SDK=../Dependencies/XboxXBE-Recomp TK=../xboxrecomp XBE=/path/to/PAL/default.xbe bash build_switch.sh
```

The build verifies the PAL image and SDK revision. It uses the existing SSX
analysis for call targets, shader inputs and hand-edited functions. The SDK
translates the game, Clang compiles the guest for Cortex-A57, and devkitA64
links the Switch platform. The NRO is in `dist/switch/ssx3nx`. Keep that
folder, all translated code and your game data private.

The platform still uses SSX3NX's patched xboxrecomp kernel, input, audio,
NV2A and deko3d renderer. The guest bridge copies register state across native
calls, maps Xbox addresses and yields the guest CPU at loop heads. Of 20,799
mapped entries, 104 have native overrides or guards and 20 use the previous
C bodies for guards or translation gaps. Two unresolved references in those
bodies retain the platform stubs. The SDK checkout needs no changes.

Use `SSX3NX_XBE=0` for the older C build. Docker and Windows keep that path
by default. The native SDK build uses separate `build/migrate` and
`build/sdk-switch` directories. Delete the generated `build/migrate/key`
to force guest regeneration.

## Post-generation memory access

After the existing SDK fixups, `prepare.py` runs `post_codegen.py` on
the generated guest partitions. It recognizes absolute low RAM operands
and simple stack offsets. The compiler can fold bounds checks on fixed
addresses. Stack switches and operands crossing the 64 MiB boundary
still use the page map and device handlers. Dynamic pointers keep the
original translation. Loop headers carry a compiler memory barrier in
`ssx_loop()` so polling loops still observe updates from other threads
without forcing per-access `volatile` on straight-line code.

The build key includes the pass and the memory helpers. To check changes,
run `python3 -m unittest test_xbe_post_codegen` from the tools directory
and `python3 tools/arm64/check.py` from the repository root.

## Linear guest window

`XBE_WINDOW=1` maps guest RAM and the contiguous heap at their guest offsets
from one host base (`src/switch/guest_window.c`). It defaults to off.

```sh
XBE_WINDOW=1 bash build_switch.sh
```

`src/xbe/window.h` then sends every operand the SDK emits through one test,
`address & 0x7c000000`. Zero means low RAM or 0x80000000-0x83FFFFFF, and the
access is a plain load or store at `base + address`. Devices, mirrors, the
tiled view and unmapped addresses still take the page map. The hand-written
helpers and the platform keep the page map, whose entries point into the
window.

On a Switch Lite the generated code shrank from 61.0 to 38.7 MB. Two 90 s
Metro-City runs of each build gave an update + render p90 of 11.5 and 12.0 ms
with the window, 13.3 and 14.1 ms without. Both held 60 FPS.

The window needs the process code memory calls the other XboxXBERecomp ports
use on Switch. The loader's heap stays locked under it, so this build ends the
process on exit instead of returning to the Homebrew Menu. Run
`XBE_WINDOW=1 SDK=build/sdk python3 tools/arm64/check.py` to test it offline.

## ThinLTO and sample PGO

These options apply to the Clang-generated guest on native Linux Switch
builds. The platform and bridge still use devkitA64. Use matching versions
of Clang, ld.lld, llvm-symbolizer and llvm-profdata (tested with LLVM 22).
Both options default to off. Save each NRO and ELF before the next build
because the output paths are shared.

```sh
# ThinLTO only, with a relocatable link before devkitA64 links the platform
XBE_THINLTO=1 bash build_switch.sh

# Training build with source locations
XBE_SAMPLE_PROFILE=collect bash build_switch.sh
mkdir -p build/bench
cp build/sdk-switch/ssx3_recomp.elf build/bench/train.elf
cp dist/switch/ssx3nx/SSX3NX.nro build/bench/train.nro
```

Collection builds enable SD logging. Applying a saved profile leaves it off.
Use `SWITCH_OPTS="-DSSX3NX_PROFILE=OFF"` to collect over nxlink without card logs.

Open the netloader before each training race as in the
[profiling guide](../../docs/profiling.md). Set SWITCH to the console's IP.
Run this command once per event, changing event to 1 for Metro-City,
0 for Snow Jam and 2 for Happiness.

```sh
event=1
nxlink -a "$SWITCH" -s -p ssx3nx60/SSX3NX-dev.nro build/bench/train.nro --args \
    RECOMP_AUTONAV=race,event="$event" RECOMP_SKIP_INTRO=1 SSX3NX_BENCH_SECONDS=65 \
    SSX3NX_GUEST_PROF=1 SSX3NX_SAMPLE_PCS=1 SSX3NX_GUEST_PROF_HZ=1000 \
    >"build/bench/train$event.txt" 2>&1
```

The sampler pauses the game thread briefly during races and sends batches of
48 module-relative program counters. No symbol file is needed on the console.
Use the exact ELF that produced the training NRO. A different ELF can map a
sample to the wrong function without an error. Recollect after changing
the translation, compiler or source layout. Keep the ELF, logs and profile local.

```sh
python3 tools/xbe/sample.py build/bench/train.elf \
    build/bench/train1.txt build/bench/train0.txt build/bench/train2.txt \
    -o build/bench/races.prof
XBE_SAMPLE_PROFILE=build/bench/races.prof bash build_switch.sh
# Save the PGO-only outputs before building the combined variant.
XBE_SAMPLE_PROFILE=build/bench/races.prof XBE_THINLTO=1 bash build_switch.sh
```

The converter counts samples at generated source locations, attributing
inlined helpers to their outer guest call sites. It excludes platform
code and unresolved locations. It does not collect indirect-call targets.
For timing, disable sampling and use the same Metro-City benchmark for
every variant. Compare draw counts as well as frame times.

### Switch Lite comparison

On 2026-12-13 the training set contained 124,560 game-thread samples from
three 65-second runs. The converter resolved 68,523 samples in 1,675 guest
functions. The table uses separate 90-second Metro-City runs at handheld
720p and 1020/384/1331 MHz with sampling off. CPU p90 is the 90th percentile
of the logged update plus render window averages. Busy frames have at
least 900 incoming draws. FPS uses CPU present intervals.

| Build | NRO MiB | Draws/frame | FPS | CPU p90 ms | ≥25 ms | Busy frames | Busy FPS |
|---|---:|---:|---:|---:|---:|---:|---:|
| Default | 57.78 | 489.7 | 59.989 | 15.3 | 1 | 547 | 59.891 |
| ThinLTO | 54.68 | 680.4 | 60.000 | 15.7 | 2 | 1173 | 59.932 |
| PGO | 58.37 | 796.2 | 59.959 | 15.8 | 3 | 2111 | 59.882 |
| Both | 55.30 | 796.8 | 59.775 | 16.7 | 5 | 2218 | 59.546 |
| PGO repeat | 58.37 | 726.5 | 59.976 | 15.0 | 0 | 1518 | 59.909 |
| Default rebuild | 57.78 | 455.9 | 59.951 | 15.2 | 3 | 311 | 59.087 |

Routes varied between launches. The PGO-only and combined runs had
similar average draw counts, but different geometry and draw distributions
can still change the result. ThinLTO gave the smallest executable.
These runs did not establish a consistent FPS improvement or meet the
14 ms CPU p90 target. Both options remain opt-in.

## Render calls

For the pinned PAL build, `prepare.py` specializes direct calls with return
addresses in 0x1E0000–0x1FFFFF when the generated code saves and reloads
EAX, ECX, EDX and ESP. The caller still pushes the guest return address.
On a hit, `ssx_direct` reads local registers and updates only the result
registers, stack pointer and any affected x87 state. The original SDK
call handles misses, including device addresses and disabled native leaves.

| Helper | Direct sites | Work |
|---|---:|---|
| 00149A80 | 9 | Inline NEON matrix multiply, loading both inputs before writing |
| 0013B2E0 | 4 | Convert and pack four color channels with the standard 0–255 scale |
| 00212388 | 79 | Truncate the x87 top to EDX and EAX, then pop it |

Use `TK=../xboxrecomp SDK=../Dependencies/XboxXBE-Recomp python3 tools/arm64/check.py`
to check the SDK paths after generating the PAL sources. Follow the
[Metro-City procedure](../../docs/profiling.md) for hardware comparisons.
Setting `SSX3NX_XBE_NO_LEAVES=1` disables other native helpers too. Compare
against the previous binary to measure this change in isolation.

### Metro-City measurements

Two temporary builds on a Switch Lite at 1020/384/1331 MHz contained both
versions of the 24 affected callers. Each group of four renders randomly
used ABBA or BAAB order. A ran the original calls and B used the local
register paths. Timing covered the in-game render on the game thread.
The first group after the briefing was discarded. Each row is a separate
race, so differences between rows cannot isolate the cost of color packing.

| Baseline calls | Groups | A mean | B mean | Mean saving | Saving in groups averaging ≥11 ms |
|---|---:|---:|---:|---:|---:|
| NEON color packing | 992 | 8.931 ms | 8.899 ms | 0.032 ms | 0.083 ms (274 groups) |
| Scalar color packing | 1,007 | 9.237 ms | 9.190 ms | 0.046 ms | 0.072 ms (362 groups) |

The paired timings show a small reduction in render time. They include
preemption and can carry queued work between frames. Separate full races
varied with the route and did not establish a sustained FPS gain.

## Native draw queue and materials

The Switch SDK bridge validates the queue with `ssx_draw_entry` and walks
the linked entries in `ssx_draw_chain` (001EE440). Each entry still dispatches
the material and draw callbacks in guest order. The loop rereads the next
index after drawing and preserves the scheduler check between entries.

For 001EB1D0, `ssx_material` handles matching pipeline state and color.
It checks all four texture stages and calls the binder for each change.
The translated function handles other materials, unfamiliar getters
and unsafe inputs. Set `SSX3NX_NATIVE_MATERIAL=0` to switch both loops
and texture binding back to the translation.

After a Switch build, running the SDK ARM64 checks above compares both
loops with the generated PAL functions. The tests cover 2,048 material
cases including texture binds and unbinds, fallback conditions, and
chains of 1–64 entries with instrumented callbacks.

On Metro-City with the same Lite clocks and four-render comparison
described above, A used the translated loops and B enabled both native
loops. In 1,012 groups, render time averaged 9.784 ms for A and 9.737 ms
for B. In the 331 groups averaging at least 11 ms across both paths, the
means were 11.778 and 11.672 ms. This measures game-thread render time.
The callbacks still issue the same draws.

## Native texture binding and indexed draws

The PAL texture lookup (00200FC0) and SetTexture (0022FAF0) share one
native path. It updates guest reference counts, texture state and NV2A
commands. A final release or ring wrap goes through the original functions.

For indexed draws (00231470), the translation can return to the existing
native packet writer after 002381C0 flushes pending state. If any check
fails, execution continues at 0023148D without replaying the flush.
The ARM64 tests simulate a texture state flush, then compare the packet
and register results for counts 0–8,192 at all eight word alignments.

Using the same randomized Metro-City procedure on the Lite, A kept
the previous material loop and clean draw path. B also enabled the
change listed below. Each row is a different race. Compare A and B
within a row because the route and workload vary between races.

| Change | Groups | A mean | B mean | Mean saving | Saving in groups averaging ≥11 ms |
|---|---:|---:|---:|---:|---:|
| Indexed submission after flush | 1,014 | 7.125 ms | 6.970 ms | 0.155 ms | 0.234 ms (123 groups) |
| Texture binding | 1,012 | 8.621 ms | 8.466 ms | 0.155 ms | 0.226 ms (223 groups) |
| Both | 1,013 | 6.201 ms | 5.938 ms | 0.263 ms | 0.479 ms (51 groups) |

The combined saving was 0.270 ms in ABBA order and 0.255 ms in BAAB
order. The heavy group estimate has a smaller sample and more uncertainty.

## Earlier ARM64 comparison

These pre-link results predate the Switch memory and scheduling changes.
They cannot predict the final binary size or frame rate.

Run `tools/xbe/run.sh` in the experimental worktree. It expects an existing
deko3d build in `../SSX3NX` and the fork at 66e2a25 in
`../Dependencies/XboxXBE-Recomp`. BASE, SDK and XBE override the paths.
Use devkitA64 16.1, Clang and llvm-nm 22, Python 3, CMake and Ninja. Keep all
outputs under the ignored build directory. The local CSV is `build/arm64/sizes.csv`.

## Measurements

The baseline is SSX3NX 190f99c with patched xboxrecomp 193e299, reserved
guest registers and checked guest memory access. Rebuilding partitions
0, 40 and 76 from the current generated C yielded byte-identical objects.
Both GCC builds target Cortex-A57 with the SSX release optimization settings
at -O3. Clang uses the fork's usual cross compilation setup at -O3.

| Pre-link guest symbol sizes | Functions | SSX GCC | Fork GCC | Fork Clang |
|---|---:|---:|---:|---:|
| All common addresses | 18,412 | 32,727,356 | 9,033,560 | 8,346,716 |
| Closely matched bodies | 14,488 | 19,312,728 | 5,427,540 | 5,058,596 |
| Closely matched race functions | 12 | 247,072 | 48,260 | 41,672 |

The close match requires the same start, next entry and guest instruction count
in the main .text section. It excludes wrapped replacements and bodies containing
traps, including divide checks. This controls for some differences in code discovery.
It does not prove equivalence. Helpers outside function symbols, runtime work and
link-time changes are excluded. The current port performs extra memory checks.
The fork's smaller objects may partially reflect work a Switch runtime would need
to restore.

The optional prof1.txt log contains four 30-second race samples. We selected
functions from self-time rows, excluding inclusive and other-thread data.
23 of 30 names matched generated bodies, six referred to wrappers, and one
address (00043D70) was inside another translated function. Adding it as an
explicit seed in a separate translation recovered the entry. No matched
profile function contained an unsupported instruction. The results are
unweighted byte totals, not execution times.

## Compatibility findings

- All 77 partitions and the mapping compiled and linked with ld -r under
  each compiler. No guest subroutine symbols remained unresolved. Runtime
  and system imports still need implementations at final link.
- The XBE uses XDK 5558, for which the fork has no layout. Translation
  used the existing SSX code sections and indirect-call seeds without an
  XDK layout. No other game's layout was substituted.
- The fork emitted unsupported instructions in 86 bodies. Two overlap
  existing dispatch entries, 0023FF48 and 00253390. Both contain similar
  repeated byte patterns suggesting data. Confirm reachability before porting.
- GCC 16.1 crashed on unaligned arguments. The local GCC shim constrains
  indirect targets and one cosine argument to registers. Clang compiled
  the original translation unchanged. The shared SDK was not modified.

## Terrain strips

The SDK build uses one private bulk method for ordinary opaque terrain
strips in the PAL loop at 001F97F2. The record is defined in
`src/switch/ssx_terrain.h`. The executor validates its tag, index count
and length before consuming it. The game retains the original path for
unsupported states, resource destruction, ring pressure and multipass
draws. The toolkit hook comes from `patches/xboxrecomp-terrain.patch`,
applied by `scripts/setup.sh`.

Set `SSX3NX_XBE_NO_TERRAIN=1` to compare with the ordinary packets.
Disabling native leaves or materials also disables this path, as does
requesting a frame trace or pushbuffer survey. The ARM64 checks exercise
strip lengths 1 through 1,000 at all eight word alignments. See
[the Metro measurements](../../docs/profiling.md#whole-terrain-draws-on-metro-city)
for the paired CPU results.
