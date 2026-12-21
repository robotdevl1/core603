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
is an app template a game fills (`-Pgame.dir`).

## How it was made

Clean room: our own code, written from how the hardware behaves (MAME, which
is adapted in places with its credit kept; Supermodel read and run for
comparison, never copied) and from the games' programs studied with our own
tools. The findings are written up in Cab603's TECHNICAL.md for now.

## Licence

MIT (LICENSE). Third-party code and its licences: THIRD_PARTY.md.
