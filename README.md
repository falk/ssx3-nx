# ssx3-nx

An experimental Nintendo Switch port of SSX 3 with a native deko3d renderer.
The performance target is 720p at 60 FPS.

This project continues [sBananz/SSX3NX](https://github.com/sBananz/SSX3NX)
in a separate repository. The original fork point is
[6c544f6](https://github.com/sBananz/SSX3NX/commit/6c544f62b1aad064e5b1023c8715308911074ab6).
The earlier fork is [falk/SSX3NX](https://github.com/falk/SSX3NX).
The new history starts with the Switch renderer and frame pacing changes,
the XboxXBERecomp migration, and support for profiling SDK-generated code.

## Build for Switch

Supply your own **PAL Xbox copy of SSX 3** with `default.xbe` and `data/`.
Keep the game, translated sources, shaders, and resulting NRO private.

Follow the [build guide](docs/building.md) and the [SDK notes](tools/xbe/README.md).
Native Linux builds translate the guest with [falk/XboxXBERecomp](https://github.com/falk/XboxXBERecomp).
The Switch platform still uses the patched xboxrecomp kernel, input, audio and
NV2A support. Windows and Docker use the legacy translator by default.

The build produces `dist/switch/ssx3nx/SSX3NX.nro`.
See [Switch setup and controls](switch/README.txt) for installation and settings.
See [hardware profiling](docs/profiling.md) for the automated Snow Jam test.

Release builds leave SD logs untouched. Save games and settings still work.
For diagnostics, use `nxlink -s` or a local [Debug or Profile build](docs/building.md#switch-logging).

## Graphics on Switch

In the deko3d build, open **Options** from the main menu or pause a run. Press **−** for **Graphics**.
Use the D-pad to select a row and change its value. **A** applies all changes and saves them to
`graphics.cfg` beside the NRO. **B** or **−** discards the edits.

| Setting | Choices | Effect |
|---|---|---|
| Filtering | Off, mipmaps, 2×, 4× or 8× AF | Mipmaps reduce shimmer. Anisotropic filtering keeps sloping surfaces sharp. |
| SMAA | Off, 1× | Smooths jagged edges. |
| SSAO | Off, half resolution | Adds contact shadows. |
| RCAS | Off, low, medium, high | Sharpens the final scene, including upscaled frames. |
| Dynamic res | Off, auto | Adapts the scene between 720p, 630p, 540p and 450p based on GPU time. |
| FSR 1 | Off, EASU | Reconstructs a 720p picture from a smaller scene using edge-adaptive upscaling. |
| Motion blur | Off, low, medium, high | Uses camera motion for scenery and individual screen velocities for identified rival riders and boards. Keeps the player sharp. |
| Soft particles | Off, on | Fades snow-spray point sprites where they intersect the ground. |
| Shadows | 128, 256, 512 | Sets the side length in pixels of the square rider shadow maps. Larger maps use linear filtering. |

For **native 720p**, set **Dynamic res** and **FSR 1** to **Off**.
With only FSR enabled, the input stays at 540p. With both on, FSR runs only on reduced-resolution frames.
Dynamic res alone uses bilinear upscaling. RCAS strength is independent. The HUD is drawn at 720p after the
scene pass. Filtering and shadows also work in split screen. The other enhancements target single-player runs.

**Defaults** are 4× AF, dynamic resolution, FSR 1, medium RCAS, low motion blur, soft particles and
256-pixel shadows. SMAA and SSAO start off. Existing saved choices take priority over these defaults.
Older four-setting files keep their choices and get the defaults for the five new rows.
The deko3d graphics menu supersedes the old `RECOMP_ANISO` and `RECOMP_SHADOW_RES=1` template values.
Combining every effect can drop the frame rate below 60 FPS even at the lowest dynamic resolution.

For testing, launch overrides take precedence over saved choices. Use `SSX3NX_AF=0/1/2/4/8`
(1 selects mipmaps), `SSX3NX_SMAA=0/1`, `SSX3NX_SSAO=0/1` and `SSX3NX_RCAS=0/1/2/3`.
The new overrides are `SSX3NX_DRS=0/1`, `SSX3NX_FSR=0/1`, `SSX3NX_BLUR=0/1/2/3`,
`SSX3NX_SOFT=0/1` and `SSX3NX_SHADOWS=0/1/2` (128/256/512).
The [SMAA shader and lookup tables](src/deko/smaa/LICENSE.txt) and
[AMD FidelityFX FSR 1](src/deko/fsr/ffx_fsr1.h) are used under the MIT license.

## Frame pacing

During 60 FPS gameplay, early frames can wait up to 4 ms before presentation while the GPU works.
Late frames go straight to presentation. The wait uses the display clock and turns off in menus or
when using the 30 FPS or adaptive modes. Set `SSX3NX_PRESENT_US=0` to disable it.
Use `SSX3NX_PRESENT_US=2500` for a 2.5 ms limit.
For diagnostics, `SSX3NX_PACING_STATS=1` logs the intervals between CPU returns from presentation.
These timings include queue waits and cannot measure when frames appear on screen.

## Credits and acknowledgments

SSX3NX stands on the work of these projects and people:

| Who | What |
|---|---|
| [**sBananz**](https://github.com/sBananz) | [SSX3NX](https://github.com/sBananz/SSX3NX), the original Nintendo Switch port and the basis of this repository. |
| [**TGP482**](https://github.com/TGP482) | [XboxXBERecomp](https://github.com/TGP482/XboxXBERecomp), upstream of the [SDK fork](https://github.com/falk/XboxXBERecomp) used here. |
| [**sp00nznet**](https://github.com/sp00nznet) | [**xboxrecomp**](https://github.com/sp00nznet/xboxrecomp), the static recompiler and Xbox runtime used by the platform and compatibility code (MIT). Also [flatout2-sw](https://github.com/sp00nznet/flatout2-sw), whose Switch clock code the clock handling follows (MIT). |
| [**DevCrashDay**](https://github.com/DevCrashDay) | [**OpenTrickyNX**](https://github.com/DevCrashDay/OpenTrickyNX), the SSX Tricky Switch port. Its Switch platform layer (libnx entry, settings file, clocks, audio, input, Mesa NVK renderer work, Switch save fixes), build scripts and Windows builder were adapted for this port (GPL-3.0-only). |
| [**GiZcesi**](https://github.com/GiZcesi) | [**OpenTricky**](https://github.com/GiZcesi/OpenTricky), the SSX Tricky PC port that OpenTrickyNX is built on. |
| [**MatiasRiveraC**](https://github.com/MatiasRiveraC) | [SSX Tricky PC](https://github.com/MatiasRiveraC/SSX-Tricky-PC), the recompilation work OpenTricky continues. |
| [**Koen Hendriks**](https://github.com/koenhendriks) | [**SSX3-recomp**](https://github.com/koenhendriks/SSX3-recomp), the SSX 3 PC recompilation this port starts from: the game hooks, renderer, audio and reverse engineering (GPL-2.0-or-later). |
| [**xemu**](https://xemu.app) | The Xbox GPU and audio emulation that parts of the renderer and audio are adapted from (LGPL-2.1-or-later), and the accuracy reference. |
| [**devkitPro**](https://devkitpro.org/) | devkitA64, libnx and the Switch portlibs. |
| [**Mesa**](https://mesa3d.org/) | The NVK Vulkan driver, and its Switch build. |
| [Capstone](https://www.capstone-engine.org/), [Ghidra](https://ghidra-sre.org/) | Disassembly and reverse engineering. |
| **EA Canada** | For making *SSX 3*. |

The original port was made with AI assistance from **Claude** (Anthropic).

## Legal

- SSX3NX is an unofficial fan project. It is not affiliated with or endorsed by Electronic Arts, EA Canada, Microsoft or Nintendo.
  *SSX* and *SSX 3* are trademarks of Electronic Arts, Xbox is a trademark of Microsoft, and Nintendo Switch is a trademark of
  Nintendo.
- **No disc image, game data, music or video is distributed**, and neither is the original game executable. You need your own
  legally obtained copy of the game. Keep your generated build and game files private.
- Licences: this project is distributed under the **GNU General Public License v3.0 only** (`GPL-3.0-only`, see [LICENSE](LICENSE)),
  because it includes code from OpenTrickyNX under that licence. Code from SSX3-recomp was released under GPL-2.0-or-later and is
  used here under GPL-3.0. The xboxrecomp changes in `patches/` follow xboxrecomp's own licences (MIT, and LGPL-2.1-or-later for
  the parts adapted from xemu).
