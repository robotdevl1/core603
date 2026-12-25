# CLAUDE.md: lasting knowledge for core603

A Sega Model 3 core (README.md): split from Cab603 in December 2026 (its
plan: `../Reel603/docs/plans/CORE_SPLIT.md`, phase 2). Games on it:
`../Cab603`, `../Reel603`, `../Siren603`, each with this as its submodule `core/`.

## Rules

- **It names no game.** No set name, address or behaviour of one game in
  `src/core/`: a game hands its own through the hooks (`app::GameModule`,
  `app::HeadlessGame`, `BoardHooks`, `SceneExtras`, `WideLayout`,
  `ui::GameLines` / `GameRows` / `GameScreen`, `ui::ProgramText`).
- **Holds no part of any game** (ROMs, anything decoded or translated from
  them, captures, hashes of whole regions). Before a push:
  `tools/dev/check_sharing.py` from a game's folder with the sets made
  (e.g. `cd ../Cab603 && core/tools/dev/check_sharing.py ../core603/src ../core603/tools ../core603/tests ../core603/android ../core603/assets ../core603/docs`).
- **Clean room**, as Cab603's CLAUDE.md says (MAME adapted with credit,
  Supermodel never copied; other people's Model 3 ports never used).
- **Players see no change** from a core change unless meant: after one, in
  each game on it: its build against this checkout (`-DCORE_DIR=../core603`),
  its tests, its `tools/dev/regress.sh` (Cab603: `REGRESS_BUILD=<dir>`).
  Checks take turns in a game's folder (`tools/dev/check_lock.sh`,
  `out/check.lock`): a second waits; a new script that clears `out/` sources it.
- **Keep the context small**: every request re-reads all of it. Independent
  commands together in one reply; find lines with `grep -n`, then read that range
  once (about 150 lines at most). The usage check is the games' skill
  `token-check` (core work is done from a game's folder, so it is counted there).
- A change touching a game and the core: "Keeping core and the games in sync" below.
- Commits as `robotdevl1 <360178232+robotdevl1@users.noreply.github.com>`;
  public on GitHub (`robotdevl1/core603`): never anything naming the
  maintainer. MIT, holder "robotdevl1".

## Keeping core and the games in sync

(The maintainer, 2026-12-25; the games' CLAUDE.md have the short form.) GitHub's
`main` is the one truth. There are four checkouts of this repository on the
machine (`../core603` and each game's `core/`): a commit left in one of them is
unknown to the others, and their histories part.

1. **Before work on core, or on a game's code**: `git fetch` in the checkout and
   look at `git status` and `git log --oneline HEAD..origin/main`. Start a core
   change from `origin/main`, never from an older pin.
2. **A core change is pushed the same session**, once checked (tests, the
   regress of the game in hand and of Cab603, `check_sharing.py`): no need to
   ask. Not finished or not checked: not on `main`; a local branch, named in the hand-over.
3. `origin/main` moved meanwhile: **rebase** commits no game has pinned; **merge**
   when one is already pinned by a game's commit (a rebase would lose the pin). Never
   force-push `main`: a pin must stay reachable.
4. **Then the game's bump**, its own commit naming the core commit and what it
   brings. A game's pin is always a commit on GitHub and one that game was tested with:
   it does not follow `main` by itself.
5. **The other games** take it at the start of their next code task, not in this
   session. What they must do for it (a hook changed, a default, a `regress.sh`
   switch) goes in the core commit's message, on a line beginning `Games:`.

## Commands

```
cmake -S . -B build -G Ninja && ninja -C build    # the libraries and core603_tests
ctest --test-dir build                            # core603_tests (CI on every push)
cd tests/app && ../../tools/build_windows.sh --package   # the test app for Windows (CI); build_android.sh --app: the APK
```

## Docs

- `docs/TECHNICAL.md`: the core's findings (the board, the picture, the
  sound, the poll-loop skip, the recompiler, the import, the Windows build,
  Android), moved from Cab603's TECHNICAL on 2026-12-21 **under Cab603's
  section numbers** (2, 5, 6, 7, 8, 16, 17), so "TECHNICAL 8 ..." in the
  code finds them here; the other numbers are Cab603's. Read it by section
  (`grep -n '^##' docs/TECHNICAL.md`), never whole. A finding about the
  core is written here, under its own `###` heading.
- `.claude/rules/` (cpu-board, video, sound, ui): the core's rules by
  area; Cab603's rules hold only its own part and point here.
- The skills that run a game (`check-exact`, `study-routine`,
  `mame-reference`, `video-debug`) stay with Cab603 for now (they need its
  sets, EEPROMs and headless tool).

## Known, to do

- The tools run from a game's folder and take its names from its
  `core603.conf` (README "The tools"; `tools/game_conf.py` / `.sh`): no set
  or program name of a game in them. Done for the build scripts, `romtool.py`,
  `fn.py`, `jit_exact.sh`, `mem_matrix.sh`, `win_check.sh`, `crom_touch.py`,
  `check_sharing.py`, `version.cmake`, then the rest of `tools/dev/`
  (`mame_romsets.py` takes `SETS`, `BOARDS` holds the Model 3 sets it knows)
  and `tools/mame/` (2026-12-21; scripts tied to one game's program, its RAM
  or its menus' pixels, stay with the game: Cab603's `tools/mame/`).
- CI: Linux (libraries + `core603_tests`), and the test app `tests/app/`
  (`core603_demo`, no set) built for Windows (run under Wine) and Android
  by the game scripts (docs/TECHNICAL 16 "The test app"). A new
  `GameModule` / `HeadlessGame` hook: give the demo its empty one too.
  A game's words in the core's screens: `ui::ProgramText`, never in `src/core/`.
