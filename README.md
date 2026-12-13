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
