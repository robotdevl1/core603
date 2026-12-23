# core603

A Sega Model 3 core for native PC ports of Model 3 games: the PowerPC 603
interpreter and its recompiler (MIR, run on the player's machine), the
board and its devices, the Real3D scene walk, a Vulkan renderer, the sound
boards (SCSP, 68000, DSB2, DSBZ80), the menus' framework, an SDL3 window
shell and a headless tool. It names no game: a game project builds on it and
hands it the game's hooks.

**No part of any game is here, and none is needed to build or test it.** A
game built on the core reads the player's own ROM zips on the player's
machine.

The first game on it is [Cab603](https://github.com/robotdevl1/Cab603)
(Daytona USA 2: Power Edition, Scud Race Plus), which the core was split from
in December 2026. Cab603 takes it as a git submodule at `core/`.

## Building

Needs CMake 3.20+, a C++20 compiler, `glslc`, Vulkan headers (fetched when
missing) and SDL3 (the system's, or `-DD2_FETCH_SDL=ON`). Other libraries are
fetched at pinned commits (THIRD_PARTY.md).

```
cmake -S . -B build -G Ninja
ninja -C build
ctest --test-dir build        # core603_tests: the recompiler against the interpreter, known answers, settings, files, GPU driver
```

`-DD2_HEADLESS_ONLY=ON` builds without SDL (no `core603_app`).

The test app, `tests/app/` (`core603_demo`: the smallest game, every
`app::GameModule` hook empty, no set known, so the window opens on its ROMs
screen), is how the core builds for Windows and Android without a game; CI
builds it on every push, with the scripts a game uses, from its folder:

```
cd tests/app && ../../tools/build_windows.sh --package   # build-win/, dist/Core603Demo-win64.zip
cd tests/app && ../../tools/build_android.sh --app       # build-android-app/core603_demo.apk
```

It is also the smallest example of a game on the core (`demo_module.h`,
`main.cpp`, `headless_main.cpp`, `core603.conf`, `android/`).

## Using it from a game

```cmake
add_subdirectory(core core603)          # or -DCORE_DIR=../core603 while changing both
add_library(mygame STATIC ...)          # the game's app::GameModule, BoardHooks, SceneExtras, ...
target_link_libraries(mygame PUBLIC core603_ui)
add_executable(mygame_headless headless_main.cpp)
target_link_libraries(mygame_headless core603_headless mygame)   # app::headless
add_executable(mygame_window main.cpp)
target_link_libraries(mygame_window core603_app mygame)          # app::run
```

| Library | What |
|---|---|
| `core603_board` | CPU, recompiler, the Model 3 board, 315-5881, comm and drive boards, tile generator, sound, the ROM import |
| `core603_video` | the Real3D scene and the Vulkan renderer (shaders built in) |
| `core603_ui` | menus, settings, controls' bindings, logo, game font, title picture, the Outfit fonts |
| `core603_headless` | `app::headless`: the headless tool's body around a game's `app::HeadlessGame` |
| `core603_app` | `app::run`: the window (SDL3) around a game's `app::GameModule` |

The game's include paths are the core's `src/` (`#include "core/board/model3.h"`).
Helpers: `tools/embed.cmake` (a file as a C array), `tools/version.cmake`
(a version from git), `${CORE603_WIN_RC}` (the Windows manifest). `android/`
is an app template a game fills (`-Pgame.dir`). The game's words in the
core's menus and usage (its name, its programs' names, its zips on the ROMs
pages, its Android app id) are its `ui::ProgramText` (`program_text()`).

## The tools

`tools/` holds the build scripts (`build_windows.sh`, MinGW-w64;
`build_android.sh`, the headless program or the APK), the import
(`romtool.py`) and the hardware tools (`tools/dev/`: `fn.py` one routine of
a game's program and its callers, `jit_exact.sh` the recompiler against the
interpreter, `win_check.sh` Windows under Wine against Linux,
`mem_matrix.sh`, `check_sharing.py`, `check_regions.py` the import against
MAME's memories, `mame_romsets.py` a game's ROM table from MAME's driver,
`check_lock.sh` one check at a time in a game's folder,
`vpad.py` / `vwheel.py` virtual pads and wheels, ...; `tools/mame/` MAME
scripts: `shots.lua` snapshots with timed inputs, `trace.lua`, sound and
UART logs) and `tools/video/make_video.py`, a video from a list of clips
(docs/TECHNICAL.md 5r). They
are run from a game's folder and read what they need of it from its
`core603.conf`: shell lines `KEY=value` (`tools/game_conf.py` reads them for
Python, `tools/game_conf.sh` for bash). For example, a game with one set:

```
NAME=MyGame              # the packages: dist/MyGame-win64/MyGame.exe
PROGRAM=mygame           # the window program's CMake target
HEADLESS=mygame_headless # the headless program's
ENV_PREFIX=MYGAME        # MYGAME_VERSION, MYGAME_KEYSTORE, ...
KEY_NAME=mygame          # the release key: ~/.config/mygame/mygame-release.p12
SETS="setname"           # the first is the tools' default
EEPROM_setname=ref/setname-eeprom.bin
ROMSETS=tools/romsets.json
RACE="1300:coin,1400:start"   # inputs to a race; RACE_GAS: gas from that frame on
ANDROID_DIR=src/android  # the app's part: game.properties, res/, java/
WIN_PLAY=PLAY.txt        # the Windows package's notes
LINUX_BUILD=build        # the Linux build folder win_check.sh compares with (default build)
```

(Comments go on their own lines in the real file.) Cab603's is the full
example, with the keys `jit_exact.sh` (`JIT_RACE`), `fn.py` (`RACE_FRAME`) and
`mem_matrix.sh` (`MEM_KINDS`, `RACE_LOOP`) read.

## How it was made

Clean room: our own code, written from how the hardware behaves (MAME, which
is adapted in places with its credit kept; Supermodel read and run for
comparison, never copied) and from the games' programs studied with our own
tools. The findings are written up in `docs/TECHNICAL.md`.

## Licence

MIT (LICENSE). Third-party code and its licences: THIRD_PARTY.md.
