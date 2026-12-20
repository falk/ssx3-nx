SSX 3 for Nintendo Switch (SSX3NX)
==================================

A native Switch port of SSX 3 (PAL Xbox version), built from a static
recompilation of the game. This build uses deko3d and targets
1280x720 at 60 FPS. Frame rate varies during play.

This package does NOT contain the game's data. You need your own copy
of the PAL Xbox disc.


WHAT YOU NEED
-------------
- A Switch running custom firmware (Atmosphere) with the Homebrew Menu.
- Your own dump of the PAL Xbox SSX 3 disc: default.xbe and the data folder.
- About 7.5 GB free on the SD card: ~2.1 GB for the game files, plus ~5.2 GB
  of emulated Xbox hard disk that the game creates the first time it starts.


INSTALLING
----------
1. Copy the "switch" folder from this zip to the root of your SD card.
   You should end up with:

     sdmc:/switch/ssx3nx/SSX3NX.nro
     sdmc:/switch/ssx3nx/SSX 3 env.txt
     sdmc:/switch/ssx3nx/README.txt

2. Copy your disc dump into a "game" folder next to it:

     sdmc:/switch/ssx3nx/game/default.xbe
     sdmc:/switch/ssx3nx/game/data/...

3. Start the Homebrew Menu by opening a game while holding R
   (title override). Don't use the Album: homebrew started from there
   doesn't get enough memory to run the game.

4. Pick SSX 3 (SSX3NX). The first start takes a little longer while the
   emulated hard disk (Partition0-5.img) is created.


CONTROLS
--------
Riding uses the PS2 layout by default:

  B          jump
  Y          boost / tweak
  A          handplant
  L R ZL ZR  the four grabs
  X (or -)   reset

Menus use the Nintendo buttons: A to confirm, B to go back.

The on-screen button prompts, the Options > Controller page and the
loading screens all show the Switch buttons. To use the Xbox layout
instead, set SSX3NX_PS2_CONTROLS=0 in the settings file.

If you install in a different folder, keep sdmc:/switch/ssx3nx/ available
for the generated control map and button prompts.


SETTINGS
--------
Open Options from the main menu or pause a run, then press Minus for
Graphics. Change settings with the D-pad. A saves them to graphics.cfg
beside the NRO. B or Minus cancels the changes.

New installations use native 720p. Dynamic Res and FSR 1 are optional.
If you previously saved either setting, turn both off for native 720p.

For other settings, edit "SSX 3 env.txt".
Set RECOMP_SKIP_INTRO=2 to skip the long intro.
Set RECOMP_FPS_OVERLAY=1 to display the frame rate.
Set RECOMP_FPS30=3 to allow adaptive 30/60 FPS.

The supplied handheld profile requests 1020 MHz CPU, 384 MHz GPU and
1331.2 MHz memory.


SAVES
-----
Your saves are stored inside the emulated hard disk, the Partition*.img
files in sdmc:/switch/ssx3nx/.

  Deleting those files deletes your saves.

Back them up if you reinstall. When updating to a new version, replace
only SSX3NX.nro (and the settings file if you want the new defaults).


IF SOMETHING GOES WRONG
-----------------------
- "default.xbe was not found": check the game folder layout in step 2.
- Black screen, broken textures, odd geometry or crackling audio: section 6
  (Troubleshooting) of the settings file has one switch per symptom.
- When reporting a bug, include the build version, the steps to reproduce
  the problem and what happened. Release builds do not write logs to SD.
  Developers can capture diagnostics on a PC with nxlink -s. Debug and
  profile builds write SD logs when launched from the homebrew menu.
  Build with SWITCH_OPTS="-DSSX3NX_PROFILE=ON" for profiling, then use
  SWITCH_OPTS="-DSSX3NX_PROFILE=OFF -DCMAKE_BUILD_TYPE=Release" to reset.


KNOWN ISSUES
------------
- Optional boost effects and CRT processing are unavailable.
- Character select once showed some flickering textures; it hasn't been
  seen again. If you see it, try SSX3NX_NATIVE_RENDER=0 in the settings file.


AMD FIDELITYFX SUPER RESOLUTION
-------------------------------
Copyright (c) 2021 Advanced Micro Devices, Inc. All rights reserved.
Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files(the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and / or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions :
The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
