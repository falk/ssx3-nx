# SSX3NX with XboxXBERecomp

Native Linux Switch builds on this branch use [falk/XboxXBERecomp](https://github.com/falk/XboxXBERecomp)
at the revision in `tools/xbe/sdk.rev`. Install devkitPro as described in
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
mapped entries, 84 use existing native overrides and 21 use the previous
C bodies for guards or translation gaps. Two unresolved references in those
bodies retain the platform stubs. The SDK checkout needs no changes.

Use `SSX3NX_XBE=0` for the older C build. Docker and Windows keep that path
by default. The native SDK build uses separate `build/migrate` and
`build/sdk-switch` directories. Delete the generated `build/migrate/key`
to force guest regeneration.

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
