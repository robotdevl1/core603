# CLAUDE.md: lasting knowledge for core603

A Sega Model 3 core (README.md): split from Cab603 in December 2026 (its
plan: `../SegaBassNative/docs/plans/CORE_SPLIT.md`, phase 2). Games on it:
`../Cab603` (a submodule at `core/`), later Reel603 (`../SegaBassNative`).

## Rules

- **It names no game.** No set name, address or behaviour of one game in
  `src/core/`: a game hands its own through the hooks (`app::GameModule`,
  `app::HeadlessGame`, `BoardHooks`, `SceneExtras`, `WideLayout`,
  `ui::GameLines` / `GameRows` / `GameScreen`, `ui::ProgramText`).
- **Holds no part of any game** (ROMs, anything decoded or translated from
  them, captures, hashes of whole regions). Before a push:
  `tools/dev/check_sharing.py` from a game's folder with the sets made
  (e.g. `cd ../Cab603 && tools/dev/check_sharing.py ../core603/src ../core603/tools ../core603/tests ../core603/android ../core603/assets`).
- **Clean room**, as Cab603's CLAUDE.md says (MAME adapted with credit,
  Supermodel never copied; other people's Model 3 ports never used).
- **Players see no change** from a core change unless meant: after one, in
  each game on it: its build against this checkout (`-DCORE_DIR=../core603`),
  its tests, its `tools/dev/regress.sh` (Cab603: `REGRESS_BUILD=<dir>`).
- A change touching a game and the core: committed here first, then the
  game's submodule bumped, in one session.
- Commits as `robotdevl1 <360178232+robotdevl1@users.noreply.github.com>`;
  public on GitHub (`robotdevl1/core603`): never anything naming the
  maintainer. MIT, holder "robotdevl1".

## Commands

```
cmake -S . -B build -G Ninja && ninja -C build    # the libraries and core603_tests
ctest --test-dir build                            # core603_tests (CI on every push)
```

## Docs

The hardware findings are still in `../Cab603/TECHNICAL.md` (sections 2, 5,
6, 7, 8, 16, 17, 18 "core split") and its `.claude/rules/` (cpu-board,
video, sound, ui); moving them here is the split's next step. Until then a
finding about the core is written there.

## Known, to do

- The tools run from a game's folder and take its names from its
  `core603.conf` (README "The tools"; `tools/game_conf.py` / `.sh`): no set
  or program name of a game in them. Done for the build scripts, `romtool.py`,
  `fn.py`, `jit_exact.sh`, `mem_matrix.sh`, `win_check.sh`, `crom_touch.py`,
  `check_sharing.py`, `version.cmake`, then the rest of `tools/dev/`
  (`mame_romsets.py` takes `SETS`, `BOARDS` holds the Model 3 sets it knows)
  and `tools/mame/` (2026-12-21; scripts tied to one game's program, its RAM
  or its menus' pixels, stay with the game: Cab603's `tools/mame/`).
- CI builds Linux only; Windows and Android builds of a small test app later.
