# Building SSX3NX by hand

**On Windows, you don't need this page:** the [SSX3NX Builder](windows-guide.md) installs everything and builds the game
for you. This page is for Linux and macOS, or for building without the builder.

## What you need

| | |
|---|---|
| **Docker** | Docker Desktop on Windows and macOS (started before you build), or Docker Engine on Linux. It provides the Switch compiler: devkitPro's `devkitpro/devkita64` image, about 3 GB, downloaded on the first build. An installed devkitPro works too (`DEVKITPRO=...`). |
| **On Windows** | [MSYS2](https://www.msys2.org/). In its **UCRT64** shell: `pacman -S --needed git mingw-w64-ucrt-x86_64-python mingw-w64-ucrt-x86_64-python-capstone` |
| **On Linux or macOS** | Git, Python 3 and `capstone` (`scripts/setup.sh` sets up a virtual environment with it). |
| **Switch graphics** | devkitPro's `deko3d` and `uam` packages. The source build defaults to deko3d. |
| **The game** | Your own ***SSX 3* Xbox disc, PAL release**, as files: `default.xbe` and the `data` folder. `python3 tools/extract_iso.py game.iso SSX3` unpacks a disc image. Other regions and the PS2 / GameCube versions won't work. |

## 1. Lay out the folders

The scripts expect three folders side by side:

```
<anywhere>/
  ssx3-nx/         this repository
  xboxrecomp/      the recompiler toolkit (step 2 creates it)
  SSX3/            your game files: default.xbe + data/
```

```bash
git clone https://github.com/falk/ssx3-nx.git
cd ssx3-nx
```

Set `XBE=/path/to/default.xbe` to select a different location. The native SDK builder also checks
`disk/SSX3/default.xbe` and `build/ssx3-game/default.xbe` in this checkout.

## 2. Set up the toolkit (once)

The setup script clones xboxrecomp v0.13.1 and applies the runtime, Switch, race, index,
pacing, terrain and logging patches. Run it again when upgrading from a previous build.
It applies missing patches to a compatible checkout and reports conflicts with local edits.

```bash
bash scripts/setup.sh
```

On Windows, run it from the MSYS2 **UCRT64** shell, in the repository folder.

## 3. Build

For native Linux builds, install devkitPro, CMake, Ninja and Clang, set
`DEVKITPRO`, and prepare a dedicated SDK checkout from the project root.

```bash
git clone https://github.com/falk/XboxXBERecomp.git build/sdk
git -C build/sdk checkout --detach "$(cat tools/xbe/sdk.rev)"
export SDK="$PWD/build/sdk"
export PY="${TK:-$PWD/../xboxrecomp}/.venv/bin/python"
```

See the [SDK notes](../tools/xbe/README.md) for the translation steps.
For Docker builds, start Docker first.

**Windows** (the batch file opens MSYS2 for you):

```powershell
.\build_switch.bat
```

**Linux or macOS:**

```bash
./build_switch.sh
```

The script translates your `default.xbe` to C (a few minutes, only the first time) and compiles
`dist/switch/ssx3nx/SSX3NX.nro` (10 to 30 minutes the first time, then only what changed). The output folder also gets
`SSX 3 env.txt` and a player `README.txt`.

| Build option | |
|---|---|
| `XBE=/path/to/default.xbe` | Your game's `default.xbe`, if it isn't in `../SSX3/`. |
| `SWITCH_JOBS=4` | Compile fewer files at once. The translated game code takes a few GB of memory per file: use this if Docker runs short of memory. |
| `SWITCH_OPTS="..."` | Extra CMake options. The legacy build folder keeps these settings. |
| `TK=/path/to/xboxrecomp` | The toolkit, if it isn't next to the repo. |

In PowerShell, set these as `$env:SWITCH_JOBS = "4"`.

### Switch logging

SD logging is off in default, Release and RelWithDebInfo builds. For live logs on a PC use `nxlink -s`.
Use `SWITCH_OPTS="-DCMAKE_BUILD_TYPE=Debug"` or `SWITCH_OPTS="-DCMAKE_BUILD_TYPE=Profile"` for SD logs.
`SWITCH_OPTS="-DSSX3NX_PROFILE=ON"` also enables profiling logs in an optimized build.
To return to normal release settings use `SWITCH_OPTS="-DCMAKE_BUILD_TYPE=Release -DSSX3NX_PROFILE=OFF"`.

Local Debug and Profile launches write `SSX3NX.log` beside the NRO. In these builds, set
`RECOMP_GAME_STATE=1` to write the optional state file ten times per second. Collecting an
SDK sample profile enables SD logging. Applying a saved sample profile keeps Release quiet.

After translation, run `python3 tools/test_switch_logging.py dist/switch/ssx3nx/SSX3NX.nro`
to check the packaged Release build and cross-compile the log writers in each configuration.
Set `SDK` to the pinned checkout after an SDK build. Leave it unset to test the legacy build.
Set `TK` to select the patched toolkit if you have several checkouts.

### Shader compilation

The translation step also creates `src/recomp/gen/deko-shaders.txt` from the local executable.
The build uses `uam` to compile those vertex programs and combiner states. A general shader handles
unrecognized draws. For an existing checkout with translated C files, run the following before building.

```bash
python3 tools/deko_xbe.py /path/to/default.xbe src/recomp/gen/deko-shaders.txt
```

Keep these generated inputs, the compiled NRO and shader traces private.
Set `RECOMP_VKR_STATS=1` to see fence, display acquisition and submission times on Switch. Its GPU span runs from the first to
the last scene command. The renderer submits each frame's scene at once, so the span is the GPU's own time.
`SSX3NX_DEKO_KICK=256` also submits every 256 draws. The span then includes time the GPU waits for more commands.
The vertex shader reads the game's own vertex bytes for each draw's index range and converts them itself, so the
executor does not convert vertices on the CPU. The `[DEKO]` line counts these draws and their bytes as `raw`.
`RECOMP_VSH_RAW=0` restores the CPU conversion for comparison.
The `[DEKO]` line counts draws using a generic vertex or fragment shader. To use the older Switch
Vulkan backend, supply `NVK_SDK` and `SWITCH_OPTS="-DSSX3_DEKO3D=OFF -DSSX3_VULKAN=ON"`.

### Measuring race performance

The handheld settings request 1020 MHz CPU, 384 MHz GPU and 1331.2 MHz memory.
The port caps handheld and docked CPU requests at 1020 MHz, including requests from older settings files.
The Switch build keeps the original Xbox draw distance even with older settings files.
The default 60 FPS mode uses display sync and waits up to 4 ms before presenting early frames.
Physics runs at 60 Hz. Set `SSX3NX_PRESENT_US=0` to measure display sync alone.
To force the native 720p default over saved settings, set `SSX3NX_DRS=0` and `SSX3NX_FSR=0` together.
Set `RECOMP_FLIP_HZ=60` to compare against the previous software limiter with display sync.

Enable `SSX3NX_PACING_STATS=1` to log 60 intervals per `[PACE]` line in microseconds.
These measure the time between returns from the present call on the CPU. Actual scanout
timing can differ.

The game advances one 60 Hz update per tick of its own frame timer. On Switch, that timer's clock
(KeTickCount) is locked to the display's vsync events, so updates and refreshes cannot drift apart
and produce a repeated or skipped frame every few seconds. The clock stays within 0.5% of real time.
`SSX3NX_PACING_STATS=1` also logs the measured refresh rate and the lock as `[VSYNC]` lines.
Set `SSX3NX_VSYNC_CLOCK=0` to compare with the CPU counter clock. For timed nxlink runs, `SSX3NX_BENCH_SECONDS=130` returns to hbmenu
after 130 seconds including startup. Leave it unset for normal play.

Set `XBOX_SHOW_FPS=1` and `SSX3NX_SPLIT_STATS=1` for one-second log summaries.
Compare the same section of a race after the countdown. The `[FPS]` lines report the frame rate.
The `[SPLIT]` lines time simulation updates and rendering on the game thread. One update and one
render together have to fit within 16.67 ms to sustain 60 FPS. For a comparison with the toolkit's
original memory access routines, rebuild with `SWITCH_OPTS="-DSSX3NX_FAST_ACCESS=OFF"`.
To compare the hand-written game routines with the translated versions in the same build,
set `SSX3NX_NATIVE_RENDER=0`. The deko3d renderer and batched vertex decoder stay enabled.

### Checking the ARM64 optimizations

After generating the game code, Linux users with devkitA64, libnx and `qemu-aarch64` can run
`python3 tools/arm64/check.py`. Set `SDK` to the pinned checkout for SDK coverage, including the
native stream and terrain paths. Set `TK` to override the search in `build/xboxrecomp` and `../xboxrecomp`.
The script compiles a temporary test executable from your local translation. It checks registers,
matrices and command buffers against the translated routines, compares both vertex layouts with
the scalar decoder, and tests unaligned memory accesses, upload boundaries and x87 rounding.
It requires no console or game assets beyond the generated code.
Run `python3 tools/test_deko_constants.py` to check the shader generator’s constant mapping,
including the fallback for relative addressing.

## 4. Copy to the SD card

1. Copy `dist/switch/ssx3nx/` to `sdmc:/switch/` on your SD card.
2. Copy your game files into a `game` folder inside it, so that `sdmc:/switch/ssx3nx/game/default.xbe` and
   `sdmc:/switch/ssx3nx/game/data/` exist.

Then play as described in the [README](../README.md#playing).

## How it works

The build translates the game's Xbox code to C with
[xboxrecomp](https://github.com/sp00nznet/xboxrecomp) and compiles it for the Switch's ARM CPU. The Xbox's graphics, sound and
controller hardware are reimplemented on top of deko3d, `audout` and `hid`, through devkitPro's libnx. It is the
Switch port of [SSX3-recomp](https://github.com/koenhendriks/SSX3-recomp), with the Switch platform layer from
[OpenTrickyNX](https://github.com/DevCrashDay/OpenTrickyNX).

The same sources still build the PC version (Windows and Linux): see [PC-README.md](PC-README.md).
