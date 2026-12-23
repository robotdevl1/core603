# Third-party code and references

## In the project

| What | Where | Licence | Notes |
|---|---|---|---|
| 315-5881 decryption (MAME `src/mame/sega/315-5881_crypt.cpp`, 0.289; Andreas Naive, Olivier Galibert, David Haywood) | `src/core/board/sega5881.cpp` | BSD-3-Clause (text below) | adapted: MAME's device plumbing replaced by our small class (`sega5881.h`, ours, MIT) |
| Musashi 68000 core (Karl Stenerud) | fetched at build time (CMake `FetchContent`, commit `313ebf1`), not in the repo; our `src/core/sound/musashi/m68kconf.h` | MIT | the sound board's and the DSB2's 68000 |
| MPEG audio decoder (MAME `src/devices/sound/mpeg_audio.*`, 0.289; Olivier Galibert) | `src/core/sound/mpeg_audio.h`, `.cpp` | BSD-3-Clause (text below) | copied whole, its header kept; only MAME's `emu.h` include replaced by standard headers. The DSB2's MPEG-1 Layer II music |
| ROM list (MAME `src/mame/sega/model3.cpp` ROM_START blocks, 0.289) | a game's `romsets.json` (made by `tools/dev/mame_romsets.py`; the core holds none: Cab603 holds its own) | BSD-3-Clause (text below) | data taken from MAME's source: chip names, sizes, offsets, CRC-32 / SHA-1 and the 315-5881 keys, which identify the player's chips; no ROM contents |
| Z80 core (Nicolas Allemand, github.com/superzazu/z80) | fetched at build time (CMake `FetchContent`, commit `d64fe10`), not in the repo | MIT | the DSBZ80 music board's Z80 (Scud Race) |
| MIR (Vladimir Makarov) | fetched at build time (CMake `FetchContent`, commit `dc2c763`; our patches in `src/core/recomp/mir-patches/` applied to it), not in the repo | MIT | the recompiler's C compiler (c2mir) and code generator, run on the player's machine |
| stb_truetype, stb_image (Sean Barrett) | fetched at build time (commit `f58f558`, github.com/nothings/stb), not in the repo | public domain or MIT (the author's choice) | the menu's text, PNGs |
| Outfit typeface (Light, Regular, SemiBold, Bold) | `assets/fonts/*.ttf`, built into the program; licence `assets/fonts/OFL-Outfit.txt` (copied into the package) | SIL Open Font License 1.1, The Outfit Project Authors | the menu (from github.com/Outfitio/Outfit-Fonts at 9027738, as in Reel603) |
| miniz 3.0.2 (Rich Geldreich, richgel999/miniz) | fetched at build time (release zip, pinned by SHA-256), not in the repo | MIT | reads the player's zips (the import, `src/core/board/romset_import.cpp`) |
| SDL3 | the system's, or fetched (`D2_FETCH_SDL`) | zlib | window, sound, controls |
| Vulkan headers | the system's, or fetched from Khronos | Apache-2.0 / MIT | the renderer |
| volk (Arseny Kapoulkine, github.com/zeux/volk) | fetched at build time (CMake `FetchContent`, tag `vulkan-sdk-1.3.296.0`), not in the repo | MIT | loads the Vulkan functions at run time (none linked) |
| libadrenotools (Billy Laws, github.com/bylaws/libadrenotools), with liblinkernsbypass (same author) | fetched at build time for the Android app only (commit `8fae8ce`), not in the repo; its hooks `libhook_impl.so`, `libmain_hook.so` ship in the APK | BSD-2-Clause | opens a player-installed Vulkan driver on Adreno phones (Settings > GPU driver) |

Code written after MAME's behaviour (the Model 3 board, Real3D, 315-5881,
DSB2, DSBZ80, comm board, SCSP) is our code under MIT and says so in its header,
with the credit to MAME's authors kept (BSD-3-Clause; e.g. R. Belmont,
Ville Linde for `model3*.cpp`).

References that are **not** part of this project:

- **MAME 0.289** (`ref/mame-src`, not committed): the hardware reference;
  BSD-3-Clause.
- **Supermodel** (GPL-3): run and read to compare behaviour only. No code
  from it is copied, translated or adapted here.
- **Reel603** (SegaBassNative until December 2026; ours, MIT, robotdevl1): its code is the starting point
  (the CPU, board, renderer, sound and the front end: canvas, menus,
  settings, bindings).

## MAME's licence (BSD-3-Clause), for the code adapted from it

```
Copyright (c) the MAME authors; for src/core/board/sega5881.cpp: Andreas Naive,
Olivier Galibert, David Haywood.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice,
   this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.
3. Neither the name of the copyright holder nor the names of its
   contributors may be used to endorse or promote products derived from this
   software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
POSSIBILITY OF SUCH DAMAGE.
```
