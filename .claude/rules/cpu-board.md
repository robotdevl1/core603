---
paths:
  - "src/core/cpu/**"
  - "src/core/recomp/**"
  - "src/core/board/**"
---
# CPU, recompiler, board (docs/TECHNICAL 2, 7, 8)

`Model3` knows no game: a game's `BoardHooks` (`board_hooks.h`, set before
`load`) patches the program, tests the EEPROM, rewrites sound bytes and adds
sound sources (Cab603's: `src/games/daytona/d2_board.*`). `drive_board.*`:
the force feedback board's Z80, run once a frame; `DriveBoard::motor` the
decoded motor, + pushes right (Cab603's TECHNICAL 9c2-9c3); never let its
reply reach the game without checking.

The commands below run from a game's folder; its headless tool is
Cab603's `build/cab603_headless` (the core's `app::headless`), its sets
`data/<set>/`, its program map `tools/dev/program_map.csv`.

- PowerPC big-endian; buses 64 bits wide, MAME's masks (`ACCESSING_BITS_56_63`
  = lowest address byte). PCI devices (MPC106, Real3D DMA) little-endian.
- After a change to the CPU, the board's timing or a device's reads: the
  exactness checks (Cab603's skill `check-exact`: poll-skip and recompiler).
  A device read with side effects must not be taken back from `io_reads`.
- `Model3::tile_wait` (the tile chip's slow writes) and `real3d_pingpong` (the
  true ping-pong bit) are off unless a game sets them (TECHNICAL 5): turning
  one on moves every frame number after the boot.
- Debug hooks (`--trace`, `--break`, `--insn-hist`) turn translated code off.
  Quote `--break`/`--watch` with a condition: `'14a44:r6>1000'`; `:r15=506080` one
  value (one car), `@3860` from that frame: `'2e0c8:r15=506080@3860'`.
- The recompiler compiles each batch in a MIR context of its own, finished
  after (bug 18: a kept context held ~340 KB a block). Whatever translated
  code reads must outlive `MIR_finish`: the code (`kept_code`) and the
  data items' records (`keep_data`; c2mir's `.lcN` float constants are read
  in place). After touching `Jit::work`, run the checks several times
  (heap reuse makes a freed read show only sometimes).
- Block linking (`Cpu::run`'s inner loop, TECHNICAL 8 "Block linking"): blocks
  run one after another with the clock ticked once a chain (`pending`, via
  `tbf` / `synced`). Anything new that a translated block can change (MSR, the
  interrupt line, pages) other than through a device access must end the chain.
- The kept code (`cache/<set>/code-<os>-<arch>.bin`, TECHNICAL 8 "The kept
  code"): the generated C must not refer to anything outside the block's
  code (no imports, no float literals, no new calls MIR may leave in): put
  functions and constants in the context (`NativeCtx`, the prelude's
  `struct ctx` in the same order), helpers as macros in the prelude (never
  functions: MIR leaves calls in; TECHNICAL 8 "The helpers as macros").
  `M3_CODE_CACHE_LOG=1` says which blocks could not be kept and why. A
  prelude change drops the whole file (its key); a block's C change drops
  that block.
- A change to how blocks are formed (`Jit::note`) must change `blocks.bin`'s
  magic ("2DB1") and `KEPT_VERSION`: compiled-ahead and kept blocks go in
  whenever memory matches, whatever the list's shape (TECHNICAL 8 "Blocks
  that run on past a bc not taken").
- c2mir's strict aliasing is switched off in `Jit::work` (every memory
  operand alias 0 before `MIR_link`): the game's memory has no types, so a
  `u64` store and a `u32` load of the same bytes must stay in order.
- A multiply-add's NaN result is the PowerPC's (first NaN operand in the
  order A, B, C, quieted; else 7ff8...): `nan_of` in the interpreter, the
  same out of line (`c->nan_fn`) in the generated C; the other float
  operations leave it to the host, 1% vs 4% on the phone (TECHNICAL 8
  "Scud on ARM64: a NaN's sign"). Interpreter and emitter must agree.
- Timing varies ~10% on the laptop: compare runs back to back, nothing else busy.
- Step-dependent board code: `cfg.step` (0x15 Step 1.5, 0x21 Step 2.1); a
  change for one step must leave the other's runs unchanged.
- Code: `tools/dev/fn.py ADDR [--set SET] [--frame N]` (one routine +
  callers, run from a game's folder). Never dump or read whole listings.

```
build/cab603_headless --frames 2400 --out out/a --save out/s --no-sound --pc-hist 1200   # where time goes
build/cab603_headless ... --insn-hist 2000                         # busiest blocks
M3_NO_JIT=1 / M3_JIT_CHECK=1 M3_NO_JIT_CACHE=1 / M3_JIT_WAIT=1 # recompiler off / checked / all compiled first
M3_NO_CODE_CACHE=1 / M3_CODE_CACHE_LOG=1 / M3_JIT_TIMES=1     # kept code off / why blocks are not kept / batch and load times
M3_GAME_CPU=7 M3_JIT_CPU=0-3 (M3_SCENE_CPU, M3_SOUND_CPU, M3_MAIN_CPU) # a thread kept on those cores (Linux/Android tests; TECHNICAL 17 "Full speed, stage 1")
build/cab603_headless ... --mem-every 1000                         # memory lines: t (seconds, speed per interval), RSS, heap, free, recompiler code MB, blocks (M3_JIT_NO_TRIM=1: no malloc_trim when idle)
tools/dev/mem_matrix.sh [FRAMES] [KIND...]                     # long runs' memory by kind -> out/mem/KIND.txt (TECHNICAL 8 "The leftover memory growth")
M3_IO_HIST=1 / M3_IO_LOG=0-3000                                # device accesses by page / I/O board ports
M3_NO_JIT=1 M3_RAM_WATCH=1001a7[,LEN] ...                      # who reads/writes RAM (LEN in decimal; M3_NO_PATCH=1: unpatched)
M3_RAM_AT=4000,5000 build/cab603_headless ...                  # main RAM at those frames -> --out/ramFFFFF.bin
M3_NO_JIT=1 M3_DL_WATCH=b40 ...                                # CPU writes to a display-list word (pc, lr; M3_DMA_LOG)
M3_NO_JIT=1 M3_ROM_WATCH=ffa13350,2c240,3600 ...            # who reads the fixed program ROM in a range (hex len, from a frame)
M3_NO_JIT=1 M3_NAN_FROM=3925 build/cab603_headless ...              # where float NaNs are born (op with number inputs, or a load), from a frame
M3_EEPROM_POKE="12=3,27=1" ...                                 # settings record bytes (CRC made again)
M3_CROM_LOG=1 [M3_CROM_WHO=2600] ...; tools/dev/crom_touch.py OUT/crom_touch.bin 3000-3200   # banked ROM reads
```
gprof build: `cmake -S . -B build-prof -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS_RELEASE="-O2 -g -pg" -DCMAKE_EXE_LINKER_FLAGS=-pg` (in the game's folder), run in its folder, `gprof -b -p`.
- MIR is patched (`src/core/recomp/mir-patches/*.patch`, listed in CMake's
  `MIR_PATCHES`, applied to the fetched source, their names in the kept
  code's key). A new patch: `git -C build/_deps/mir-src add -A` (the
  patches before it applied), edit, `git diff` > the new patch, `git
  reset`; add its name to `MIR_PATCHES` (in order); changing a patch means
  a new name (the key). `bswap-insn` gives `__builtin_bswap32/64` (one insn).
  ARM64 back end changes are tested on the phone (`ex*.sh`, `ab*.sh`).
- The ROMs the program only reads (`crom_bank`, `vrom`, sound `samples`, DSB
  `mpeg`, a pack's VROM) are `plat::RomFile` mappings of their files: read
  only, a write faults (TECHNICAL 2e). `crom` (8 MB) is in memory (patched;
  a game's hooks may write it). `M3_NO_MMAP=1`: read into memory as before.
