# TECHNICAL.md: the core's findings

Every finding about the core with where it came from. Our own words; MAME
0.289 source unless said otherwise. Moved here from Cab603's TECHNICAL.md
on 2026-12-21 (the core split, phase 2 (b)) **with Cab603's section
numbers kept**, so a "TECHNICAL 8" or "TECHNICAL 17 "volk"" in the code
or the docs finds its place here: 2 (the board), 5 (the picture), 6 (the
sound), 7 (the poll-loop skip), 8 (the recompiler), 16 (the import, the
Windows build), 17 (Android). The numbers missing here (1, 3, 4, 9-15,
18) are Cab603's (`../Cab603/TECHNICAL.md`; written "Cab603's TECHNICAL
N" below). Model 3 findings shared with Step 1.0 are in
`../Reel603/TECHNICAL.md`.

Most of these were found on Cab603's games (Daytona USA 2: Power Edition
`dayto2pe`, Battle on the Edge `daytona2`, Scud Race Plus `scudplus`) and
name them as the example measured. Paths: `src/core/`, `tools/`, `tests/`,
`android/` are this repository's (they were `core/...` in Cab603);
`src/main.cpp`, `src/games/`, `src/net/` and `tools/dev/` items that are not
here are Cab603's, and older notes name files by where they were then.
A new finding about the core is written here, in the section it belongs to.

## 2. The board, Step 2.1 (`model3.cpp`)

- `model3_21`: `add_cpu_166mhz` (PowerPC 603ev at 166 MHz; Step 1.0 is
  66 MHz), the base devices; `model3_21_5881` adds the 315-5881 security
  chip; `daytona2` adds the **DSB2** (Digital Sound Board 2: its own 68000
  and an MPEG audio decoder).
- `init_model3_20` (used by both Daytona inits): `interleave_vroms()`;
  banked CROM window at `0xFF000000-0xFF7FFFFF`; Real3D DMA at
  `0xC2000000-0xC20000FF`; **MPC106** config address `0xFEC00000`, data
  `0xFEE00000`, registers `0xF8FFF000`.
- `init_dayto2pe` / `init_daytona2` add a **second banked ROM window**:
  reads at `0xC3000000-0xC37FFFFF`, bank set by writing the top byte at
  `0xC3800000` (`daytona2_rombank_w`): bank = `(~byte) & 0xF`, base =
  user1 + 0x800000 + bank * 0x800000; the same write also moves the
  `0xFF000000` window. MAME's patches for both games are commented out: the
  games run unpatched.
- Memory map (`model3_10_mem` and the Step 2 additions): work RAM
  `0x00000000-0x007FFFFF`; Real3D status `0x84000000`, command `0x88000000`,
  display list `0x8E000000`, polygon RAM `0x98000000`; comm board
  `0xC0000000-0xC003FFFF` (`m3comm`); I/O 315-5649 `0xF0040000`; sound UART
  `0xF0080000`; backup SRAM `0xF00C0000`; system registers `0xF0100000`; RTC
  `0xF0140000`; 315-5881's RAM `0xF0180000-0xF019FFFF` and its registers
  `0xF01A0000`; tile generator: character RAM `0xF1000000`, tilemaps
  `0xF10F8000`, palette `0xF1100000`, video registers `0xF1180000`; fixed ROM
  `0xFF800000-0xFFFFFFFF`. **Checked in stage 2**: from power-on through the
  attract, a coin, START and the course and car select, `cab603_headless`
  reports no access outside these devices.
- The 315-5881 reads its source through `crypt_read_callback`: word `addr`
  is at `0xF0180000 + 4 * addr` (every other 32-bit word of that RAM is
  unused).

### 2a. Our board (`src/core/board/model3.*`, stage 2)

Started from Reel603's Step 1.0 board (ours); what Step 2.1 changed:

- **What a set needs** comes from `data/<set>/romset.json`
  (`m3::Config::load`): `step` ("2.1" -> 0x21), `cpu_mhz`, `key_5881`,
  `rombank2`, `music`. One board class serves all steps.
- **CPU speed**: 166 MHz, bus 66 MHz. Time base = bus / 4, so one tick per
  10 instructions (`tb_divider = round(cpu / (bus / 4))`; MAME's
  `m_tb_divisor` comes out the same). `cycles_per_line` = cpu_hz / (57.52 Hz
  * 424 lines) = 6806. The boot screen measures the clock and reads
  **66.399 MHz** (MAME 66.400).
- **CPU version**: Step 2.x has an IBM 603R ("Goldeneye", MAME
  `PPC_MODEL_603R`, PVR `0x00071202`); the boot screen shows "MPU VER.0007
  REV.1202" as in MAME. Step 1.x keeps the 603e value.
- **SPR 268/269 writes** (the read-only time base): the boot ROM writes 0
  to 268 at `0xFFF0306C`; MAME ignores it, so do we (no log).
- **MPC106** (Step 2.x) at the addresses above; the Real3D answers PCI
  device 13 with ID `0x178611DB` (Step 1.x: `0x16C311DB`).
- **JTAG ASIC IDs** differ per step (`JtagTap::load_ids`, MAME
  `tap_set_asic_ids`).
- **Real3D DMA** at `0xC2000000` (MAME `real3d_dma_r/w`): source, dest, a
  length word that starts the copy, a busy bit that clears after
  `cpu_hz / 20000` cycles, IRQ bit; byte-swap unless bit 7 of the endian
  register. Step 1.x keeps the 53C810 at `0xF9000000` instead.
- **315-5881** (`src/core/board/sega5881.*`, adapted from MAME's
  `315-5881_crypt.cpp`, BSD-3, credits in the file and `THIRD_PARTY.md`):
  registers at `0xF01A0000` as 16-bit lanes of 64-bit words (lane 0 ready,
  0x10 address low, 0x12 address high, 0x18 subkey, 0x1C decrypt). Its input
  is the RAM at `0xF0180000` (word n at `+4n`). Used from the first attract
  frames on (~40 reads per frame).
- **Second ROM bank** (`rombank2`): reads at `0xC3000000`, written at
  `0xC3800000`; also moves `0xFF000000`.
- **Sound board**: Daytona's 16 MB sample ROM banks through bit 0x10 of the
  68000's control word (`SoundBoard::set_ctrl`; first taken from MAME as
  bit 0x20, wrong: 6 "The sample ROM's upper half").
- **The RTC** with a fixed start date (`--rtc`, test runs) runs on emulated
  time **to the instruction** (`cpu.cycles / cpu_hz` at each read). The
  boot times the CPU against the RTC's seconds: with the RTC stepped per
  frame it read 65.794 MHz, and with no advance at all the boot never got
  past the system screen (it waits for the seconds to change).

### The PowerPC interpreter (`src/core/cpu/ppc.*`; written up 2026-12-17 for the guide, 3a)

- **From the books**: the PowerPC architecture books and IBM's 603e
  user's manual; MAME only for board-level values (the PVR, the time
  base divisor, the ignored SPR 268 write; 2a above). Came from
  `../Reel603` (Step 1.0, a 603e at 66 MHz).
- **State**: plain fields (`ppc::State`), `XER` split into SO / OV / CA /
  byte count; the recompiler's code reads the same struct.
- **Memory**: no address translation (games map 1:1 with BATs, seen in the
  traces); BATs and segment registers stored, never used. `Bus`: 64 KB
  pages pointing at host memory holding big-endian bytes (load = index,
  `memcpy`, byte swap), else the board's `io_r*` / `io_w*`.
- **Time**: one instruction = one cycle; TB and DEC move every
  `tb_divider` instructions (10 at 166 MHz); DEC passing zero sets
  `dec_pending`. `Model3` calls `Cpu::run(target)` once per video line
  (6806 instructions) and sets `irq_line` (a level) between calls.
- **Exceptions**: `SRR0` = return PC, `SRR1` = old MSR bits, MSR keeps only
  IP and ME (LE from ILE), vector base `0xFFF00000` when MSR[IP] (the boot
  clears it); taken at the next instruction with EE on, DEC first. An
  unknown instruction or SPR is reported (20 at most) and raises 0x700.
- **Floats**: host doubles; single ops round through `float`; `fctiw`
  follows FPSCR[RN]; the multiply-adds' NaN is the PowerPC's (`nan_of`,
  section 8 "Scud on ARM64: a NaN's sign").
- **Seen** (`--break 900`, PE, new save): the first decrementer interrupt
  at frame 66 after 191,295,607 instructions, MSR 0x1000 at the vector.
  Speeds, 1200 frames, laptop: kept code ~360%, interpreter alone ~190%,
  and without the poll skip 51-52%; all end at the same PC.

### 2c. The comm board (`src/core/board/comm.*`; MAME `m3comm.cpp`, BSD-3, MetalliC)

At `0xC0000000-0xC003FFFF` on Step 1.5 and later:
- `+0x00000-0x0FFFF`: comm RAM, one 64 KB bank of 128 KB (bank chosen by
  the board's 68000, `commbank` bit 0); MAME stores it with byte addresses
  `^3` for the 68000's side, we keep the host's order.
- `+0x10000-0x101FF`: 16-bit registers, one in the upper half of each 32-bit
  word (register = byte offset / 2, MAME's numbering), byte-swapped. Read:
  0x00 = 1 (the host waits for non-zero, then writes 0), 0x10 / 0x18 = 5
  (receive / send status), 0x82 = 0xA0, 0x88 / 0x8A = status words. Write:
  0x40-0x46 receive / send offset and size (two byte writes each), 0x88
  status 0 (releases the 68000, raises its IRQ 2), 0x8A status 1, 0xC0 the
  68000's reset (0 = hold).
- `+0x20000-0x3FFFF`: the 68000's 64 KB RAM, one 16-bit word in the upper
  half of each 32-bit word, byte-swapped.
- The boot tests the comm RAM (`0x55555555` at `0xC0000000`, pc `0x47BC`)
  and with SINGLE downloads 2182 words of 68000 program, then shows
  DOWNLOADED; the 68000 stays in reset. With no board it shows NO DEVICE.
- The 68000 itself is not run (stage 10 decision, with the maintainer): no
  emulator links Daytona 2 that way (MAME's link is debug hacks, Supermodel's
  real-68000 board stalls on these games). Our board does the 68000's part
  directly (**simulated board**, `CommBoard::link`), as found below.

### 2e. The ROMs mapped from their files (2026-12-13; `src/core/platform/rom_file.*`)

- **What**: the ROMs the program only reads are mapped from their files
  (`plat::RomFile`: `mmap(PROT_READ, MAP_PRIVATE)` + `MADV_RANDOM` on Linux and
  Android, `CreateFileMappingA` / `MapViewOfFile` on Windows), not read into
  the heap: the board's `crom_bank` (128 MB) and `vrom` (64 MB, used in place
  as little-endian words: the hosts are; the 64 MB copy at load is gone), the
  sound board's `samples`, the DSB's `mpeg` (`Dsb2`, `Dsbz80`), and each
  `DomePack`'s VROM (the dome, a Scud pack; a `shared_ptr` so copies of a pack
  share it). `crom.bin` (8 MB) stays in memory: it is patched and the Scud
  graft writes into it. Where mapping fails, or `M3_NO_MMAP=1`, the file is
  read into memory as before.
- **Why**: page-cache pages: only those read are in memory, the system drops
  them under pressure instead of swapping, and two mappings of one file share
  them (the pack maker's board and a loaded Scud pack). Found as the 4 GB
  phone's app killed while SB's pack was made (TECHNICAL 17).
- **Read only**: the CPU's read pages point into the mapping (`Cpu::map` with
  a const pointer: never writable). A write to these ROMs faults: never
  write them.
- **Checked**: `check-exact` (poll skip, JIT_CHECK 6711 blocks 0 failed,
  jit_exact 3000 and across a reboot, and with `M3_NO_MMAP=1`) EXACT; PE,
  BotE, Scud and SB-graft `--gpu` pictures identical to the build before;
  Scud packs 0 and 4 byte-identical; Windows under Wine (`win_check.sh race`)
  as Linux; on the Pixel 3 mapping works from the app's own folder on
  `/sdcard`.
- **Memory** (laptop headless `--gpu`, heap at frame 4000, before -> after):
  PE race 667 -> 444 MB, BotE 850 -> 667, Scud 532 -> 320, SB graft 764 ->
  469. A PE race without pictures: anonymous 424 -> 195 MB, with 71 MB of the
  mapped ROMs resident. The Pixel 3, headless PE race: RSS 419 -> 222 MB,
  the same speed (21.0 s against 21.1-23.7 s for 4000 frames).


### 2f. The MPC106 on Step 1.x; a game's own --press names (2026-12-21; core split phase 3)

MAME's `init_bass` (and `init_vs215`, `init_vs29815`: the inits with
`m_step15_with_mpc106 = true`) gives a Step 1.x board the MPC106 bridge
rather than the MPC105 (`machine_reset`: `step < 0x20` and the flag:
`mpc106_init`). `Config::mpc106` says so, read from the set's
`romset.json` (`"bridge": "mpc106"`; `tools/dev/mame_romsets.py` writes it
where the set's init sets the flag, and leaves the field out elsewhere, so
the other sets' tables are unchanged); `Model3::reset` then takes the
MPC106's reset values. The MPC106's address and data windows are the
same on every step. `mame_romsets.py` also leaves out regions that load no
chip (Get Bass's `cpu2` and `dsb` are only `ROM_FILL`ed with zeros).

The headless tool's `--press` asks the game first
(`HeadlessGame::press`, then its `inputs()`): Reel603's `cast`, `reel`,
rod and stick names live in the game, the core keeps its own names for
Cab603. The window's `--press` and `--press-menu` ask the game too since
2026-12-31 (`GameModule::press`, then `inputs()`; by default none taken):
before, a game's own names were "press: unknown input" there. Checked: core603_tests, Cab603's tests and `tools/dev/regress.sh`
PASSED (every race, recompiler = interpreter, poll skip = none); Cab603's
`romsets.json` made again byte-equal.

### 2g. A game's own actions (2026-12-21; core split phase 3 item 3a; `ui/bindings.*`, `ui/controls.*`)

The cabinet's actions were a fixed list for a driving cabinet (steer,
pedals, H-gate lever, views, START / SPECIAL / COIN / TEST / SERVICE) and
`Controls::update` turned them into Daytona 2's bytes. Get Bass's cabinet
(a rod, a reel, a lure stick, cast / select) has none of them, so the list
is now a table (`ui::ActionSet`: sections, and for each action its
settings.ini name, label, default key and pad input, section, `steer`).
The driving cabinet's is the default, in the old order, so the `ui::Action`
enum (STEER_LEFT ...) still indexes it and Cab603 needs no change. A game
hands its own with `GameModule::actions()`; `app::run` registers it
(`ui::set_actions`) right after `register_looks`, before any `Settings`
is made (its `Bindings` take the table's size and defaults then).

`Controls` reads every action the same way (key, gamepad, joystick, the
dead zones; `steer` actions reach 1 at the wheel's range and their
joystick gets the force feedback). With the default table it keeps the
driving mapping (eased key steering, the lever, the view, SPECIAL); with
a game's table it hands each action's value, "on" and "pressed since the
last frame" (`ui::ActionState`) to `GameModule::cabinet`, which sets the
board's bytes (main thread, each frame). The pad's Start tap / hold press
the table's `start` action. The Controls page lists a game's table by its
sections, with the stick dead zone and without the wheel and force rows.

Checked: core603_tests; Cab603 built against this checkout: its tests,
`tools/dev/regress.sh`, and its window (the Controls page as before; with
`M3_LOG_PAD=1` and keys: the steering eased out and back, gas, gears 1-2-3-2,
brake).

### 2h. A game's own tile logo (2026-12-21; core split phase 3 item 3d; `ui/arcade_look.h`, `ui/logo.*`)

A logo made from tile layers was always Scud Race's way (`make_tile_logo`:
the letters out of layer 2, "plus" from layer 1). Get Bass's title is
another shape (layer 1 the logo, layer 2 a white border behind it), so
`ui::ArcadeLook` has `tile_logo`, a game's own maker; `ui::tile_logo`
calls it when set, else `make_tile_logo`. Used by `run_to_logo` (the
window's PREPARE) and the headless `--logo`. Cab603 sets none: unchanged.

### 2i. Started by a front end: `--game`, `--no-menu`, the program's own folder (2026-12-22; `app/run.cpp`)
Asked by a player who starts each game from LaunchBox (Cab603 issue #4).
- `--game SET`: that set for this run (one of `GameModule::sets()`), as
  `--data data/SET` did; `game =` in settings.ini is not changed. An unknown
  set, or `--data` with it, ends with a message. Not made yet: the menus come
  first even with `--no-menu` (the zips are asked for there); with `--frames`
  or `--press` (tests) the run ends instead.
- `--no-menu`: straight into the game; Esc ends the program.
- **The folder**: `data/`, `save/`, `cache/` and `roms/` are looked for in the
  current folder. When no game is made there and one is beside the program (or
  nothing is made yet and only the program's folder has a `roms/`), it works
  in its own folder (`go_to_own_folder`). A made game is the test, not a
  `data/` folder: a front end can have a `Data` of its own, the same name on
  Windows. Not with `--data`, `--save` or `--shot-dir` (paths from where it was
  started), nor on Android.

### 2j. A game's own font: made on the logo's run, its own cell, colours and widths (2026-12-21; `ui/arcade_look.h`, `ui/game_font.*`, `ui/logo.cpp`, `ui/canvas.*`, `ui/frontend.cpp`)

Get Bass has no letter font in its tile RAM; its menu font is the BIG
BASS RANKING's big letters, drawn only while the ranking scrolls, 32x32
in full colour, of their own widths (Reel603's TECHNICAL 13). The core
now takes a font made by the game's own code:
- **The run.** `ArcadeLook::font_step(Model3&, f)` is called before each
  frame of `run_to_logo` (to make the attract draw it: Get Bass writes the
  ranking's initials into backup SRAM), `font_cut(const Model3&, f,
  GameFont&)` after each frame until it returns true; by `font_last` it
  must be done, else no font (`font.failed`, as before). The run goes on
  to the latest of the logo's, the title's and `font_last`; the pieces go
  to the window once the font is done and the title taken.
- **The form** (`GameFont`, `game_font.h`): cells of `font_cell_w` x
  `font_cell_h`, 16 a row, `font_rows` rows from code 0x20; `font_ascii`
  (codes as ASCII: no glyph kept at another code as Daytona's are; ◀ ▶ at
  0x8E 0x8F, ↑ ↓ · at 0x81-0x83, else `GAME_MISSING`);
  `font_full_colour` (drawn in its own colours, the text's colour only
  making it darker, by its brightest channel, or fainter); advances, a
  byte a glyph in `font.adv` beside `font.png` (empty: a fixed cell).
  `save_game_font` / `load_game_font` write and read both.
- **Drawn** (`Canvas`): an 8x16 two-colour font (`GameFont::classic`) as
  before, whole multiples, nearest; any other: each size's line
  `16 x mult x font_line` pixels at 1080 lines, each cell resampled by
  area into the atlas (alpha premultiplied, a clear pixel round each cell
  for the smooth sampling), its advances scaled and made whole.
  `game_line_h`, `game_cw` (the capitals' mean advance), `game_rule` (a
  rule's thickness), `game_proportional`, `game_fit`, `game_wrap`.
- **Laid out** (`frontend.cpp`): the arcade pages take their cells from
  `game_cw` / `game_line_h` / `game_rule` (for an 8x16 font exactly the
  `8 x k`, `16 x k`, `k` they used); `fit_g`, `wrap_g`, `width_g` measure
  by width only for a proportional font, else count characters as before.
Checked: core603_tests; Cab603 built against this core (against a copy
of the core before): `--arcade-pieces` font.png, title.png, title.scene
for dayto2pe and scudplus byte-equal; its main menu and a page in the
window the same (only the attract behind them differs, by the window's
timing); its tests; its `tools/dev/regress.sh`. Get Bass's font made by
`--arcade-pieces` and by the window's PREPARE the same, the window
taking it when made; its menus at 16:9 and 4:3, pause.
Left to the game: glyphs a font lacks (Get Bass's `[ = ] - : /` and the
arrows), and a BIND row's label may run into its key name (the label's
room ends a character past the key column, as before).

### 2k. A game's own menu colours and label size (2026-12-21; `ui/arcade_look.h`, `ui/frontend.cpp`)

`ArcadeLook::menu_band` (the stripe under a page's name, flat bands top
to bottom, a black line under; empty: the chequered band and the menu
colour's line), `menu_edge` (the panels' lines, the sections' and
credits' rules, the scroll bar), `menu_bar_l` / `menu_bar_r` (the chosen
row's bar, left to right, the right at half the alpha) and
`menu_labels_small` (every label of a page at the hints' size, the
Controls columns at 0.54 / 0.73 of the panel, not 0.48 / 0.74). With
`menu_edge` set the Settings' "Menu colour" row is not shown (the GPU
driver rows still follow its place). `FrontEnd::draw` takes the look of
the set shown (`own_look`) each frame. With `menu_band` the black box behind the page's
name is a pill (its ends half circles). Defaults: nothing changes (Cab603
sets none: its menus as before). Reel603 uses them (its TECHNICAL 13).

### 2l. A game's own title strip (2026-12-21; `ui/arcade_look.h`, `ui/game_font.*`, `ui/canvas.*`, `ui/frontend.cpp`)

A game's own font (`font_cut`) may also make a picture on the same run:
`GameFont::strip` (rgba, `strip_w` x `strip_h`), saved as `strip.png`
beside `font.png` (removed when there is none) and read back with the
font. The canvas packs it in the atlas at its own pixels with a clear
edge (`Canvas::strip`); the title screen draws it in place of the
chequered band, repeated across from a quarter of its width left of the
edge, its middle on the band's, each of its pixels `ArcadeLook::strip_k`
output pixels at 1080 lines (rounded to a whole multiple, at least 1),
nearest (`Canvas::image_px`, the shader's mode 3). A game raises its
`logo_version` so the window makes its pieces again. No strip: the
chequered band as before (Cab603 makes none). Reel603's is a row of the
game's lures (its TECHNICAL 13).

### 2m. The rest of the menus in a game's own look (2026-12-22; `ui/frontend.*`, `ui/arcade_look.h`)

- **Before any game is made** (the first start's ROMs screen) the set is
  empty: a program may register its colours for the set `""`
  (`set_arcade_look`); none registered: the chequered band as before.
- **A label that would be cut even at the hints' size** (2027-01-02; Siren603 at 960x540: "AMBIENT OCCLUSI"): the row's value, if shorter than its
  14-character column, moves right to make room, as far as the label needs and no further. Every other row stays where it was.
- `menu_labels_small` counts only once the game's font is there: Outfit,
  standing in on ROMs / PREPARE, was too small at the hints' size. With
  it a STATUS row's value (ROMs: READY, 26%) is at the labels' size, so
  the row's name is whole.
- **The words**: `ProgramText::resume_help`, `arcade_help`,
  `controls_help` (the lines for Resume, Game options, Controls); their
  defaults are the old racing texts. With a game's own actions (not
  `driving_actions()`) the Controls page says "PAD", not "PAD OR WHEEL",
  and its hint names no wheel or pedal.
- **The pause's foot** (hints and keys) is darkened by 0.82, not 0.45,
  with `menu_edge` set: a full-colour font has no tint to stand out from
  the game's own text there.

By reading, a program that sets none of these is unchanged (Cab603's
regress not run).

- **Before the game's font is made** (2026-12-23): leaving PREPARING for the
  background showed the old plain menus (main menu, Settings, every page) until
  the font was there: `arcade_menu` asked for the font itself. Now
  `FrontEnd::game_look`: the font is made, or the game has one to be made
  (`has_game_font`): the same layout with Outfit in the letters' place, on the
  title, the menus and the pop-up. With no strip yet the title shows the game's
  `menu_band` if it has one, not the chequers. The plain menus are left only
  for a game with no font of its own (the test app). Seen in Reel603: a first
  start, PREPARING left at once, title, main menu, every row's preview,
  Settings, and back; Cab603 not run.

### 2m2. Very wide letters, and a HUD inset left out of the title picture (2026-12-23; `ui/arcade_look.h`)

- `font_narrow` (1): a game's own font drawn this much narrower at the two
  smaller sizes (rows, hints), its cells and advances alike; a page's name
  keeps the game's width. For Siren603, whose letters are 26 pixels wide on
  average in a line of 24: at full width a setting's value column left no room
  for its name, which was cut to nothing. 1 changes nothing.
- `title_hud` (3): the title picture leaves out viewports of this priority and
  up. `run_to_logo` raises theirs to 3, which `save_title_scene` always left
  out. Siren603's patient window has priority 2.

### 2m3. A game's own band, and a title picture past the arcade's edges (2026-12-23; `ui/arcade_look.h`, `ui/title_picture.cpp`, `ui/canvas.*`, `ui/frontend.cpp`)

- `band_draw`: the game draws the band under a page's name and on the title
  screen itself, each picture (the time is given, so it can move), in place of
  the stripes, the strip and the chequers. The name's black pill is then left
  out: the game is given the name's width. For Siren603's heart monitor.
- `Canvas::line`: a straight line at any angle with round ends and a smooth
  edge; a wide `feather` makes a glow. One rounded rectangle, turned.
- The title's crop: `title_size` (1.2, the old constant), `title_top` (0) and
  `title_view` (1). Below 1 the view is drawn smaller, with what lies past the
  arcade's edges (`RenderSettings::zoom`, the logo capture's): what stands at the
  foot of the arcade's screen can then be put higher. The defaults draw as before.
- `M3_HUD_FROM=N` (debug, `--from-3d`): viewports of priority N and up left out.

### 2m4. What the player did to the menus, for a game's sounds (2026-12-23; `ui/frontend.*`)

`FrontEnd::did`, set by a game in `prepare` (`Shell::fe`): called from `update()`,
at most once a call, with MOVED (another row), CHANGED (a row's value), OPENED (a
page, a question, a closing fade) or WENT_BACK. Only for the player's input, not
for what the menus do by themselves. Not set: nothing changes. A
game's own screen (`GameScreen`) shows only as CHANGED, when it gives a request. First user: Siren603.

### 2n. A game's change to the built scene (2026-12-22; `video/scene_extras.h`, `video/scene.cpp`)
`SceneExtras::built(Scene&)`, called once a walk, last (`Scene::build`):
the game may change the finished triangles and viewports before they are
drawn or smoothed. It runs on the scene thread, on that scene alone; empty by
default, so a game without one draws as before. First user: Reel603's
Settings > Water: Clear (the lake surface's alpha, the viewports' fog).

**A substitute's nodes left out** (2027-01-01): `SceneExtras::Substitute::hide`, a sorted list of culling RAM
addresses in the substitute's memories: those nodes, at any depth below its items, are not drawn, as a node with
both bits 0x300 is not (its sibling still is). For a game that grafts a scenery with single pieces in its way
(Cab603's dome in CHALLENGE, its issue #16). Empty: nothing changes.

**A colour behind the 3D** (2027-01-01): `Scene::backdrop` (0xRRGGBB), set by a hook during the walk (e.g. in `substitute`), cleared
at each build: the picture is cleared to it and the tile layers below the 3D are not drawn. For a grafted scenery whose sky
ends where the game's own layer is black (Cab603's attract in the dome, its issue #15). 0: the layers, as the board.

### 2o. A model that starts with shared vertices (2026-12-22; `video/scene.cpp`)
A model's first polygon may take vertices from "the polygon before it"
(header 0 bits 0-3). The walk dropped such models as bad addresses (as MAME
does). Get Bass has real ones: pieces of a bass's body, whose shared vertex
is the last polygon's of the model stored just before in VROM, their own
lower detail level. `Walker::model` now looks for it among the other levels
of the node's table (`lod`): one that ends exactly where the model starts.
None: dropped as before, so other games change only where such a level
exists (Cab603's regress passes with it, 2026-12-22).

### 2p. Moving water behind a title picture (2026-12-22; `ui/arcade_look.h`, `ui/title_picture.cpp`, `ui/canvas.*`, `video/shaders/ui.frag`)

`ArcadeLook::title_split`, instead of `title_finish`: the game takes a plain
backdrop out of the drawn title picture. Each pixel's share of it goes in the
alpha, its colour is left without that share, and a light pattern (a square
tile that repeats) is cut from the title's sheets. `Canvas::title_image`
(the one way the title is drawn: title, main menu, `background`) then draws
mode 4 of `ui.frag`: colour + share x water, the water made each frame from
`ArcadeLook::title_water` (`TitleWater`: colours, horizon, repeats, squash,
motion; 0 still) and the menus' clock: a depth gradient, light shafts that
sway, the pattern overhead in perspective, bent by two slow swells while it
drifts, and two layers of motes. The pattern and motes go by the share
cubed, so what is only fogged towards the backdrop does not show them.
- **Layers** (`ArcadeLook::title_layer`, `title_layers` up to 4): the title's
  frame is drawn once a layer, the back one first, and each is split; mode 4
  lays them front to back over the water, each displaced by its own slow
  waves (`TitleWater::ripple`, and `sway`, which grows with the square of the
  height: what is rooted in the ground). Each layer runs at its own pace, so
  they are never in step. In a layer's scene the models in front of it are
  left out (what they hide is drawn: no hole when they move apart); those
  behind it are painted in the backdrop's flat colour, unlit and unfogged, so
  where they are nearer they still hide it (a reed behind a rock).
- The layers have a texture of their own (`VkRenderer::set_ui_title`, a 2D
  array at the window's size, up to 2560 wide; the UI sets' binding 1): in
  the atlas three at 1080 lines did not fit beside the fonts and came out at
  1175x661. The parameters are push constants (`UiPC`, all the 128 bytes
  every device has: no room for more); the light's tile lies in the atlas
  with a texel of itself round it, so it repeats without a seam.
- Rows near the horizon pass several texels a pixel: four taps along the
  row's own depth, else they sparkle once they move.
- `resample` weights colours by alpha: a split picture's colours and shares
  are scaled apart (windows wider than 2560).
- False from `title_split`, or no hook: the picture as before, mode 0.
- `--arcade-pieces`' title.png is then the split picture (no water in it):
  look at the water in the window (`M3_UI_SHOTS`).
- Cost, an HD 620 at full clock, 1920x1080, MSAA 4: 9.8 ms of GPU a picture
  against 6.3 still (11.5 before the motes' numbers came of one hash, the
  powers of multiplications, and near rows of one tap); 60 a second held.
  Three layers: 9.4 ms; made again for a new window size in ~550 ms.
Checked: core603_tests; Cab603 on this core (no `title_split`): its tests
and `regress.sh`'s seven races pass (2b-2p with them; the recompiler and
poll-loop exactness runs not made), its title.png and font.png for the first
set byte-equal with its build before. Its title.scene is made again once: an
earlier change (`SceneViewport` bigger), which the header notices.

### 2q. The mouse for a game's cabinet (2026-12-22; `ui/bindings.h`, `ui/controls.*`, `app/run.cpp`)

The mouse was the menus' alone. A game's table can name one action as
`ActionSet::mouse` (as `start`; -1, the default and the driving cabinet's:
nothing changes). Pressed in play, it takes the mouse or lets it go;
`ActionState::mouse` then gives `GameModule::cabinet` whether it is on, how
far it moved since the last update and its two buttons. The window holds the
mouse (SDL's relative mode: hidden, movement alone) only while a game is
played: a menu frees it, resuming takes it again. Movement and clicks under
a menu are never the cabinet's, nor is the click that chose Play.
Tests: `M3_UI_SCRIPT` takes `T:Mouse+DX+DY`, `T:MouseLeft`,
`T-U:MouseRight`.

### 2r. A title picture after the logo, mirrored, finished by the game (2026-12-21; `ui/arcade_look.h`, `ui/logo.cpp`, `ui/title_picture.cpp`)

Get Bass's title picture is the tutorial's frame 10816, after its logo's
frame (4680); Cab603's titles (1970, 1990) come before their logos (4300,
4400). `run_to_logo` now runs to the later of the two: a tile logo is
taken at its own frame on the way, a 3D logo's scene and sheets there too
(before, both were taken after the loop, at the logo's frame). `ArcadeLook`
gains `title_mirror` (the cut picture mirrored; `title_centre_x` then in
the mirrored picture) and `title_finish` (the game's own pass on the cut
picture, given the title's texture sheets: Get Bass paints its plain
backdrop). Checked: core603_tests; Cab603 built against this core, its
`--arcade-pieces` title.png and font.png for dayto2pe and scudplus
byte-equal with its build before; Get Bass's logo made by the window's
PREPARE byte-equal with the one before.

### 2s. A game's own driving cabinet (2026-12-23; `ui/bindings.h`, `ui/controls.*`, `ui/frontend.cpp`, `app/run.cpp`)

A game with its own actions (2g) may still have a steering wheel. `ActionSet::left`
and `right` name its two steering actions: then keys steer eased and the sum with
sticks and wheels comes as `ActionState::steer`, and the Controls page has the
wheel's and force feedback's rows after the first section (`force_help`: the
strength row's text, where the game's force is not a drive board's). A set
with no drive board program may set `board.drive.motor` itself in
`GameModule::after_frame`: the motor is read after it now. The lever held with
nobody at the cabinet (IN2 0x50) is the default table's alone: another
game's bits mean other things. First used by Siren603.

### 2s2. Change view asks the game for the next button (2027-01-01; `GameModule::next_view`, `Controls::next_view`)

Change view stepped VIEW1 to VIEW4 by its own count, never one twice. A game may have two cameras on one button, the second by pressing it
again (Cab603: VIEW2 in both its games), and its camera may have changed without us. `next_view()` is the button (0..3) to press next, read by the
game from its own memory; -1 (the default): the core's own count, as before. Views 1-4 by their own keys are unchanged.

**Several VIEW buttons at once** (2027-01-02, Cab603 issue #18): `Controls` kept one view number, so of two VIEW keys held only the last pressed reached
the board, since the first version; a game's views on chords could not be had. Each key now holds its own bit of IN2; Change view holds the one it chose.

### 2t. The menus at 4K: an atlas twice as wide (2026-12-25; `ui/canvas.*`, `video/vk_renderer.*`)

At 3840x2160 the arcade look's text came out in Outfit: the atlas was always 2048x4096, and at that
scale the game font's three sheets had no room below Outfit's styles, the logo and the pictures (when
one does not fit, all three are dropped). `Canvas::layout` packs at 2048 wide as before and, when any
piece had no room (`pack_atlas` false), again at 4096, the widest every Vulkan device has. The renderer
makes its image again when the width changes (`make_atlas`: after `wait_all`, with the UI set's binding
0), so smaller windows keep the 32 MB image; the wide one is 64 MB.
Checked in the window (a rootful Xwayland, HD 620): 4K shows the title and Settings as 1080p does; 1440p as before.

## 5. The picture (stage 3; `src/core/video/scene.*`, `vk_renderer.*`, `src/main.cpp`)

Reel603's renderer (its TECHNICAL.md 8 has the Real3D formats, from
MAME, and its own findings) with what Step 1.5+ / Daytona 2 needs:

#### Step-dependent formats

- **Step-dependent formats** (MAME `draw_block`, `render_one`): culling
  nodes are two words longer from Step 1.5 (word offset 0, not 2); vertex
  positions are **13.11** fixed point from Step 1.5 (17.7 on Step 1.0).
  `Real3D::step` carries the board's step to the walker. Without these the
  attract showed no 3D at all.

#### The near plane at 0.001

- **The near plane at 0.001** (was 1.0): Daytona 2's cockpit view puts the
  dashboard, wheel and pillars 0.07-0.4 units from the eye; with 1.0 they
  were clipped and the car's outer shell showed black from inside. Found
  with `--variants` (two viewports of ~1000 triangles drew nothing; their
  depth range was -0.40..0.07) and `M3_NEAR`.

#### The frustum

- **The frustum: the clip planes' tangents, not half their angles**
  (2026-12-02; `Walker::viewport`). Viewport words 12-19 are the four
  side planes' normals (x or y, z); the side's tangent at unit depth is
  their ratio (w12/w13, w16/-w17, w14/w15, w18/-w19), and words 8-9 hold
  the same as 1/(left+right) and 1/(top+bottom) (10-11: the centre; not
  always 0.5: see "Off-centre frustums" below). MAME takes atan2 of each normal and then the
  tangent of half that angle; for the 40-degree full-screen views (tangent
  0.839 x 0.650) that drew all 3D 15% too wide and 9% too tall (narrow
  viewports barely change). Found from the course select's red corners
  (model 0x72e40b: four brackets around the origin, +-7.5 x 12.5, at x
  -22.1 / +21.7 for BEGINNER / MIX, depth 36): MAME and we put them
  1.19x too far from the screen's centre, off their cards; with the
  tangents they frame each card, and the attract's 3D wheel and pedals
  (TECHNICAL 11) sit in their 2D frames, the race's 3D rev dial on its
  2D dial and the 3D course map under its panel. Supermodel reads words
  8-11 to the same frustum. Every 3D picture is wider-angled than before.

#### Off-centre frustums

- **Off-centre frustums** (2026-12-09, the maintainer's report: AT/MT's
  AUTOMATIC badge doubled, "AUTOMATIC TIC"; `SceneViewport::cx`). The
  car select's and AT/MT's sub-rectangle viewports (each car, each
  plate: Cab603's TECHNICAL 11 "Car select and AT/MT select spread") have unequal
  left and right tangents: AT/MT's 324-wide viewports at x 0 / 172 have
  l 0.42 r 0.68 / l 0.68 r 0.42, word 11 = 0.383 / 0.617 = l / (l + r),
  the place across the viewport straight ahead of the eye; car select's
  268-wide ones l 0.23 r 0.68 (0.254), the 368-wide l 0.68 r 0.57; while a
  car slides in, l or r even goes negative. We had drawn every viewport
  centred, so AT/MT's plates sat 37 px nearer the middle than their 2D
  labels and the red frame (a full-screen viewport, centred: it agreed
  with the labels), the plate's own "TIC" showing beside the label. Now
  the clip x is shifted by (l - r) / (l + r) (the vertex shader's x shift;
  the HUD spread's measures and the mirror's flip take it too): AT/MT's
  labels sit on their plates at 4:3 and 16:9; the car select's side
  plates and cars move out from the middle (EASY's plate centre 134 -> 68).
  Top and bottom were equal in every viewport of a 4200-frame run (PE and a
  Scud course) and all race viewports centred: races unchanged. MAME has
  the same fault (its label landed on the plate only because it applies
  the stale line scroll -22 doubled, below).
  - How it was found: MAME's snapshot (`ref/mame-snap/atmt`) had the label
    on the plate; ours 44 px left. Layer 1's line table there still held
    -22 from the car select (`M3_PRINT_LINES` now prints the word with
    "(off)" when bit 15 is clear), but AT/MT's register has line scroll
    off (0x80000000; car select 0x80008000), and Supermodel honours the
    bit: not the line scroll. `M3_PRINT_SPREAD` gave the plates' and the
    frame's x, `M3_PRINT_FRUSTUM` the tangents.

#### Back faces are culled only on opaque polygons

- **Back faces are culled only on opaque polygons** (the test in MAME's source,
  `header[6] & 0x800000`): the cockpit's windscreen glass (translucent) is
  seen from its back; culled, it was missing.
- **MAME itself culls nothing** (2026-12-31): it works the test out and then sets
  `back_face = 0`, so a face seen only in MAME is no sign of a fault of ours. Met in
  Daytona 2's EASY car from the driver's seat: a black band round the windscreen in
  MAME, a gap in ours. The band is one-sided and faces outwards (header word 1 bit 4
  clear); Supermodel's source drops such faces by the same bit (read, not run).

#### Plain car windows

- **`SceneExtras::plain_glass`** (2026-12-31; Cab603's issue #10): off unless a game asks.
  On, a Step 2.x game's AI cars keep their own plain glass (as `M3_AI_GLASS=0`), and the
  windscreen's painted shine (texture 0x109014) is a third as strong on polygons wholly
  within 3 units of the eye, so from inside the car only (the near chase view is 4.1 behind).
- **No highlight there either** (2027-01-01; the same issue): `model.frag` raises glass's alpha to the highlight's strength,
  so with the sun ahead the windscreen went nearly solid white, whatever its alpha. Those polygons lose flag bit 15 (specular).
  Seen on PE's BEGINNER, frame 4130, and gone with `M3_LIGHTING=0` in the same `.pic`; clear now with the enhanced lighting too.
- **Inside is the eye's place in the car, not a pane's distance** (2027-01-01; Cab603's issue #17): the chase view comes as near as
  2.75 up and 3.43 back (from 3.13 and 3.85), where some of the rear window's panes are wholly within 3 units: they alone lost their shine, more or
  fewer as the view turned. Now the eye is taken into the model's space and must lie in the box the windows make (|x| < 0.9,
  0 < y < 1.4, -1.0 < z < 1.8; the panes themselves are within x 0.75, y 0.94 to 1.23, z -0.92 to 1.73; the driver's eye is at -0.36, 1.10, 0.05),
  so all the panes get one answer. Checked on PE: the driver's seat byte-equal with before in three races, the rear window whole in the near view.

#### Culling node word 0 bit 0x80 resets the rotation

- **Culling node word 0 bit 0x80 resets the rotation**: after the node's
  own transform, the rotation goes back to the viewport's coordinate system,
  keeping position and per-axis scale (in our row-vector stack: the 3x3
  part becomes the diagonal of its row lengths). Daytona 2's hint panels
  and cockpit camera nodes use it; it moved the panels and made the cockpit
  shots match MAME's. Understood from Supermodel's New3D (read only, our
  own code); MAME lacks it.

#### Culling node word 2 bit 15: a texture offset

- **Culling node word 2 bit 15: a texture offset** for everything below
  the node (x cells bits 7-12, y cells bits 0-4, page flip bit 14, in
  32-texel cells, wrapping), and **word 0 bits 0x300 both set: node not
  drawn**. From the same reading of Supermodel; not yet seen to change a
  Daytona 2 picture. Not done from that reading: word 1 model scale (only
  renormalises lighting normals there; ours normalises anyway), LOD
  selection by distance and blending (we draw the first LOD, as MAME).
  **A LOD table's entries are models only when the node's child pointer
  has bit 24**; without it they are culling nodes to walk (Supermodel
  reads it so; found 2026-12-05 on Scud's MEDIUM, 13 such tables there,
  Cab603's TECHNICAL 15 "MEDIUM's face"). Of a node table we walk the first entry
  with bit 24 (the nearest level in use), else the last. Before, every
  entry was drawn as a model, so those subtrees were lost.
- Checked with `cab603_headless --gpu` against MAME's snapshots
  (`ref/mame-snap/pe2`), frame for frame through the attract: the race
  demo (grid, cones, the red car, INTERNATIONAL SPEEDWAY, the crash with
  smoke, the fire), the cockpit views (dashboard, gauges, wheel, glove,
  windscreen reflection), the SEGA logo, the title, the play demo, the
  RANKING tables. Ours draws the smoke and some billboards MAME shows as
  grey squares or blank.

#### List entries with bit 24: empty slots (2026-12-25; `Walker::list`)

- In a display list's entry bit 25 marks the last one and **bit 24 an entry
  not drawn, whatever its address**. Both Daytona 2 sets end lists, and fill
  otherwise empty ones, with `0x03080000` (last + empty); Scud Race Plus has
  none (4200 frames of each, attract to a race; no bit 24 on an entry that is
  not the last was met). We drew the last entry whatever its bit 24, so culling
  RAM's node 0x80000, the first loaded model (in Battle on the Edge a sheet of
  the car's textures), was drawn in each such list: over CAR SELECT after the
  choice and as it opens, over AT/MT's, and as thin strips at two other screens.
- MAME's walk has the same fault, and shows the same sheet as CAR SELECT opens.
  Supermodel skips the entry (read only, our own code).
- Checked: 168 pictures of each Daytona set, old against new: Power Edition's
  all identical (its node was drawn too, never seen); Battle on the Edge's
  differ in 24, those looked at only by the sheet or strip gone.
- Found with `M3_PICK` on the sheet, then `M3_PRINT_PATH=80000` (the lists' entries).

#### The tile generator's slow writes (2026-12-22; `Model3::tile_wait`, `tile_write_wait`)

- **On the real board a write to the tile generator takes time**; ours took
  none (~1600 words a line in a copy loop). With `tile_wait` set by the game,
  the next write waits for the one before it: ~104 words a line, ~55 for the
  character and tile RAM while a line is being drawn (the chip fetches from
  them then; the palette it does not). The figures are what others measured
  on hardware for copies from the program ROM, read in Supermodel's notes
  (`TileGen.cpp`; read only, our own simpler model: one rate per line, no
  fetch slots). A clear, which reads nothing between its writes, would go ~2.5
  times faster on the board: not modelled, so clears are too slow with it on.
- The wait moves the CPU's clock inside the device write (`Cpu::tick`), exact
  with translated code because a block ends at every device access.
- **Off by default**, and off in Cab603. Tried with Scud Race Plus (2026-12-23):
  its settled screens are the same either way, and with slow writes each change
  of screen shows a corrupted frame or two and a few black ones. Supermodel's
  notes say the real board shows those frames, so this is a choice of faithful
  or clean, not a fault mended (Cab603's TECHNICAL 14).
- Found with Emergency Call Ambulance, which loads the next still picture
  into the buffer on the screen a frame before the map changes: with free
  writes the whole picture was spoilt for a frame, with slow ones the map
  changes before most of it is overwritten (Siren603's TECHNICAL 4).

#### The Real3D's ping-pong bit (2026-12-22; `Model3::real3d_pingpong`)

- Status register 0 (Step 2.x: command `0x80000000` at `0xC2000010`, the answer
  at `+0x14`) is all ones but **bit 25, which changes once a frame**, at the line
  the tile generator's register `0x08` (`0xF1180008`, little-endian) holds:
  Emergency Call Ambulance writes 239 itself. (Supermodel's reading, read only;
  the bit's place agrees with MAME's `0x84000000` handler.) The other status
  registers read all ones; 20-32 are the line-of-sight results, not made yet.
- MAME, and so our board, inverts every bit at every read (a stand-in that
  gets games past their waits). With `real3d_pingpong` set by the game the bit
  is as above. Off by default, and Step 1.x's `0x84000000` keeps the stand-in.
- Why it matters: a game may time its frames by it (Siren603's TECHNICAL 4).

#### The tile generator's stencil (per-line column mask at `0xF7000`)

- **The tile generator's stencil (per-line column mask at `0xF7000`):
  bit 15 is the leftmost 32-pixel column, bit 0 the rightmost.** MAME has
  it the other way round (bit 0 = left; its comment cites Daytona 2's attract
  as the test), and so did our copy. Found on the play demo's hint panel
  (TIPS TO WIN): text cut at x 128-159, a stray bracket, grey boxes where
  the HANDLE and BRAKE/ACCEL boxes go (MAME the same). Layer by layer
  (`M3_LAYERS`) both layers were complete; the text rows' mask `8011` read
  from bit 15 gives the text layer columns 1-10 and 12-14, exactly the
  sentence and its bracket, and the border rows' `fff1` gives the frame
  layer columns 0-11, exactly the frame. Checked the other way too
  (`M3_MASK_MAME`): MAME's order breaks COURSE SELECT ("COU  E SELECT", as
  our stage 2 shots had it), CAR SELECT, the race HUD's lap counter and the
  "/40" under the position; ours draws all of them whole. Scud Race Plus
  (Step 1.5) agrees: its attract's AM2 badge fits our order exactly and is
  lost in MAME's (Cab603's TECHNICAL 14). Reel603
  (Step 1.0) now reads it this way too (2026-12-15); Bass never shows a
  lopsided mask (none in 20000 frames), so it is not seen there.
- A race played by script (`--press 700:coin,800:start,1000-1010:gas,
  1300-1310:gas,1500-1510:gas,1700-4200:gas`): COURSE SELECT, CAR SELECT,
  the AT/MT choice, GENTLEMEN START YOUR ENGINES, the rolling start (AUTO
  DRIVE), BEGINNER with the HUD (speed, tachometer, position, lap times,
  map, CONDITION), lap 2, BEST LAP, TIME EXTENSION, the car into the wall
  (no steering). Not compared with MAME frame by frame yet.

#### Texture filtering at a texture's edge

- **Texture filtering at a texture's edge** (the maintainer's 780M PC report: a
  vertical seam in the beginner course's sky, `out/sky`, frame 3300): the
  sky is panels side by side, and our bilinear filter (texel centres on
  whole numbers, neighbours wrapped round the texture) drew the last
  half-texel of each panel from the texture's other edge: a one-pixel
  line, and the clouds half a texel off across the join. Now (`model.frag`)
  texel centres are at +0.5, and the filter blends across a texture's U
  (V) edge only when the polygon header's word 3 bit 7 (bit 6) is set;
  else a pixel in the straddling pair takes the nearer texel on its own
  side (Supermodel's reading, read only: repeat/mirror against
  repeat-clamp/mirror-clamp; MAME reads bit 7 as colour modulation too,
  which is kept). Flags bits 13/14 in `SceneVertex`. The line is gone and
  the clouds go on across; checked on a race, car select, rolling start
  and the play demo (no new seams).

#### Open

- **Open**: MAME's windscreen reflection is stronger than ours. Why
  (2026-12-05): the glass (format 0, translucency 16/32, translucency mode
  0) is drawn by MAME at its texels' 1-bit alpha only (its textured
  translucent path ignores the polygon's translucency), so MAME's glass
  is opaque; Supermodel blends it at the polygon's 16/32 as we do. Kept
  (the maintainer, 2026-12-14, on the in-car view's swirl: fine as
  Supermodel draws it).

#### Contour depth

- **Contour depth** (2026-12-05; the maintainer's report: in the attract, near
  the end, cars drawn in front of a stand or fence near the camera). At
  attract frames ~3690-3760 the camera looks through a wire fence past a
  pillar at two cars; the cars covered both. The fence and pillar (vp 1,
  1.2 units away) are contour polygons whose translucency mode uses the
  texture's alpha, so they went to our translucent pass, which writes no
  depth; the cars (vp 3, same priority, 12.9 units) drawn after them won.
  MAME's contour drawing writes depth for every pixel passing the alpha
  test, wherever the polygon is queued. Now each viewport's translucent
  contour triangles are drawn first with a pipeline that blends and
  writes depth (`pipe_alpha_z`; `vk_renderer.cpp`), the other translucent
  ones after as before. Seen: wires over the cars, the pillar in front.
  24 frames (PE, BotE, Scud attract / selects / races) pixel-identical.

#### Depth ties

- **Depth ties** (2026-12-05; the maintainer's report: the tutorial after the
  first attract, "TIPS TO WIN", shows no gas / brake in its red and green
  bars). The panel's frame is tile layer 1; inside it everything is 3D in
  a priority-3 viewport: a grey box (model 0x409ddc, node 0x05cf1c, colour
  3f3f3f) and the two bars (0x3fa4ec green, 0x3fa503 red; their y scale is
  the pedal), all at z -22. The display list holds the bars **before** the
  box; with our ">=" depth test the later box won the tie and hid them.
  A strict ">" (`M3_DEPTH_STRICT`) shows the bars but loses the player's
  car's damage scratches, drawn after the body in the same model at the
  same depth (no "layered" bit, header word 6 bit 3, on either). So: ties
  go to the later polygon inside a model and to the earlier model between
  models: each viewport's opaque models are uploaded last to first, each
  model's polygons in their own order (`vk_renderer.cpp`;
  `inst_opaque_at` for the backdrop's second draw). Neither MAME (its
  "<=" tie rule; its tile layers broken there) nor Supermodel (">=") was
  seen to show the bars; the game's own order says the bars go on top.
  Seen: the green bar follows the demo's gas (frames 4500-6000). 31
  frames (PE, BotE, Scud) pixel-identical.

#### Decals: the 4-bit formats under contour

- **Decals: the 4-bit formats under contour** (2026-12-05; the maintainer's
  report "the AI cars' textures miss some detail"). The AI cars' sponsor
  names (Vantage Ground, Kenny's Burgers, Evangeline...) were scrambled
  or missing, the wrong name on the wrong car, in the attract and races.
  Found by the attract at frame 1850 against MAME (frame for frame) and
  the maintainer's video of another port (as a picture): texture RAM held the
  names right (page 1 from (128, 768): one 4-bit picture per nibble of
  each texel), so the decoding was wrong. The decals are contour
  (alpha-tested, header word 6 bit 31) polygons in formats 1-4. Our
  reading, checked against Supermodel's (read only): formats 1-4 take
  one byte of the texel, a luminance and an alpha nibble (1 low byte,
  luminance low; 2 low byte, alpha low; 3 high byte, luminance low; 4
  high byte, alpha low: 2 was MAME's copy of 1); **with contour only
  the luminance nibble counts, 15 being see-through** (the other nibble
  is another decal, so its "alpha" cut the wrong shapes). Two more
  fields make the colours: **header word 6's top byte 2 inverts the
  texture** (Supermodel's reading; the decals' black-on-white names come
  out white on clear), and **contour polygons are always tinted by the
  polygon's colour** (MAME's contour path does so; others only with word
  3 bit 7, kept), which makes "Vantage Ground" blue, "Kenny's Burgers"
  yellow, as in the video. Supermodel tints every textured polygon:
  **the default since 2026-12-05 (the maintainer's choice after the
  comparisons below); `--mame-tint` (cab603, cab603_headless) gives MAME's rule**.
  Tried, it greyed the grandstand's fence, which MAME draws light, and
  the extinguisher spray (MAME draws no spray to compare: a grey
  square). Side by side: `out/tint_compare.png` (local);
  20 more frames (PE, BotE, Scud: selects unchanged; races: the
  fences, stands, some road and the spray darker) in `out/tint/`. `model.frag` `decode`, flag bit
  26 (inverted); `scene.cpp`. Checked: 19 pictures (PE attract and race,
  BotE and Scud races) against the last commit: only the AI cars'
  decals change; BotE / Scud race frames unchanged or by a car's decal.

`build/cab603` (src/main.cpp, ours): the game in an SDL3 window with the
renderer, sound, the player's controls (section 9; F9 widescreen, F11
fullscreen, F12 picture, Esc quit are fixed), `--save DIR`, `--frames`,
`--press`, `--shot-at`, `--controllers`. Widescreen on by default. No menu
yet (stage 7).

#### Translucent polygons after every viewport's opaque ones

- **Translucent polygons after every viewport's opaque ones** (2026-12-08;
  the maintainer's bug 9: in the tutorial after the attract, the driver's arms
  and the black cabin floor drawn over the player's rear glass, not
  behind it). `M3_PICK` on the glass (`out/g9`, attract frame 4800): the
  glass (model 0x0e1ce, texture 0x109014, 16/32 translucent, depth 2.9)
  is in viewport 9 with the body; the driver (depth 4.2) is in viewport
  10, the same priority. We drew each viewport's opaque then translucent
  polygons before the next viewport, so the driver came after the glass,
  which writes no depth, and covered it. Supermodel (`New3D.cpp`, read
  only) draws a priority's opaque polygons of every viewport, then its
  translucent ones. Ours now does the same in three passes per priority
  (`vk_renderer.cpp`): every viewport's opaque, then every viewport's
  translucent contour polygons (they write depth, "Contour depth"), then
  the other translucent ones; within a pass the viewports in their order.
  Checked against the build before on 19 frames (PE attract / tutorial /
  race start, BotE race, Scud races; `magick compare -fuzz 3%`): changes
  only where a translucent polygon lay over a later viewport's opaque one:
  PE's cabins behind the glass, and BotE's dome trees (viewport 4, depth
  286) now in front of a cliff (viewport 6, depth 367) that was painted
  over them before. The attract's cockpit frame 3000 is pixel-identical.

#### Off-centre frustums, up and down

- (2026-12-22, Emergency Call Ambulance.) Words 14, 15 and 18, 19 (the top and
  bottom planes) are not always equal: that game's attract mode has top 1.024,
  bottom 0.256 (word 10, top / (top + bottom), 0.8), the horizon 80% down the
  picture. Taken as centred, its 3D stood 30% of the picture's height too high while its
  spotlight (screen coordinates) stayed in place, which gave it away.
- Ours: `SceneViewport::cy` = (top - bottom) / (top + bottom), NDC y downwards,
  added as `cx` is (`model.vert`, `pc.lights.y`). 0 where they are equal.

#### Scroll fog

- (2026-12-22, found with Emergency Call Ambulance, `M3_PRINT_VPL`.) A viewport's
  word 0x20 bits 0-7: a fog colour (word 0x22) laid over the tile layers
  **below** the 3D, inside that viewport's rectangle, with that opacity. That
  game's fades and flashes (the title comes out of white over 120 frames),
  coloured backgrounds, and the lettering its spotlight wipes in.
- Rule (Supermodel's behaviour, read only; our code, `scroll_fog_of`): the
  lowest priority with any gives it, the thickest there. It shows only if some
  viewport of the same fog colour has its fog on: density or start (0x23,
  0x25), scroll attenuation (0x24 bits 0-7), or a spotlight on fog with a level.
  That viewport's fog ambient (0x25 bits 16-23) dims the colour. Viewports with
  nothing to draw count, so all are collected in the walk.
- **The spotlight on fog**: colour 0x20 bits 8-10, level 0x24 bits 16-23, the
  same ellipse as the spotlight's ("The spotlight drawn", Cab603's TECHNICAL
  5d). Fog colour x level x lobe is added to the scroll fog when no depth fog is
  on, and to the depth fog on polygons (`model.frag` `spot_on_fog`, from the
  start depth on, no falling off with distance).
- `M3_NO_SCROLL_FOG=1` not drawn, `M3_NO_SPOT=1` neither spotlight (debug).
- Daytona USA 2 sets it too (Battle on the Edge, white, thin): Cab603's
  `regress.sh`, 6 of 7 runs unchanged, `bote` 0.20-0.37% of the pixels: the sky
  between the dome's roof bars hazed as the sky beside it, and the picture's last
  column. Not compared with Supermodel's picture there.
- Get Bass (Reel603) sets it over much of the game: the sky and its reflection
  take the haze the scenery has (12 of 18 pictures of a 5400-frame run, 15-54%
  of the pixels; RAM the same). Not compared with Supermodel, nor judged by eye
  on the player's screen: look at it when Reel603 takes this core.
- Not done: Supermodel also darkens the tile layers by the fog ambient when depth
  fog is on without scroll fog (its own notes call that unsure).

#### The tile layers' colour offsets

- (2026-12-22, found with Get Bass: at the end of its attract's catch the 3D
  went white and the sky and words did not.) Registers `0xF1180040` (layers 0
  and 1) and `0xF1180044` (2 and 3): bytes RR GG BB 00, each **signed**, added
  to every drawn pixel's colour. 0x7C takes black to white (31 of the
  palette's 5 bits, x 4), 0x80 white to black. MAME stores them and does not
  use them; Supermodel applies them (read only; which pair is which layers is
  its notes' "best guess": the games here set both alike nearly always).
- **Red is the word's top byte** (corrected 2026-12-22; we had red and blue the
  other way round, unseen while every fade checked was grey): Emergency Call
  Ambulance's lost patient, red then red to black in Supermodel, faded in blue.
- The fades: Get Bass 0 -> 0x7C -> 0 (frames 1620-1900, 4340-4490, headless);
  Daytona USA 2 from white into GENTLEMEN START YOUR ENGINES and to black
  (0x80) after it.
- A 32-bit write sets one register: the board used to take each write as both
  and lost the first (`model3.cpp`, the write mask).
- In a wide picture the sides are made from the plain colours and the offset
  added last (`ColourOffset` in `tilegen.cpp`), so what a layer is taken for
  does not change through a fade. `M3_NO_COLOUR_OFFSET=1` (debug): not applied.
- Checked: test `tile_layers`; Get Bass's RAM the same; Cab603's
  `regress.sh`: five of seven the same, `sb` and `scud_medium` differ in frame
  3000 alone, which is the fade to black (its recording has to be accepted).

#### The translator map's colours

- **Header word 4 bit 7 (the "translator map")**: the polygon's colour counts in
  sixteenths, 0x10 being the texture as it is, so it is taken times 16 (2026-12-22;
  `scene.cpp` `model_polys`). Supermodel's reading (read only; our own code); MAME
  names the bit and leaves it. Without it the faces were drawn at 4% instead of 63%:
  Emergency Call Ambulance's walls, pillars and bridges in shade were black.
- One frame of that game: 1743 of 32977 polygons have the bit, all textured, every
  colour 0x17 or less; no light-coloured polygon has it.
- A guess left out: 21 of them pass 0x10 (to 0x17) and would brighten the texture; we
  hold them at white, Supermodel lets them.
- Cab603's seven races: no picture changed (scudplus the same to the pixel).

#### Translucency layers

- **Translucency layers** (2026-12-08; the maintainer's report after bug 9: the
  player car's black floor still shows through the rear window at times).
  Seen headless (PE tutorial `out/g9` 4950 / 5850 / 6300 / 7200, Scud
  MEDIUM race 6116): a black patch inside the rear glass. `M3_PICK` there
  (attract 6300, 239,260): the glass (tex0 0x109014, depth 2.9), the
  cabin floor (0x1002cb, 5.2) and between them at 5.1 **the game's own
  shadow under the car** (72 vertices, tex0 0x1ec812, translucent dark):
  the shadow lies just above the cabin floor, so seen through the glass
  it blackened the floor.
- **Why the board does not show it** (Supermodel `New3D.cpp`,
  `R3DFrameBuffers.cpp`, `R3DShaderCommon.h`, read only): translucent
  polygons go to one of two layers by polygon header word 6 bit 17
  ("translucency pattern select"); each layer is drawn with depth test and
  depth writes on and no blending, so in a layer only the nearest
  translucent polygon of a pixel is kept; the two layers are then laid
  over the opaque picture. The glass and the shadow both have the bit
  (word 6 0x006b8000, 0x047f8781): the glass hides the shadow.
- **Ours** (`scene.cpp` flags bit 29 = that bit, translucent only;
  `vk_renderer.cpp`): each viewport's translucent triangles go contour /
  layer 0 / layer 1; per priority, after the opaque pass, the contour pass
  and layer 0 (blended as before), layer 1 is drawn twice: depth only
  (`pipe_alpha_depth`, every viewport's of the priority), then its colour
  with the usual blending pipeline, whose depth test (>=) now passes only
  the nearest (`invariant gl_Position` in `model.vert` so both passes
  agree). Layer 0 keeps blending every polygon (the board keeps its
  nearest too, but a second depth pass would need the opaque depth again;
  not needed so far). `M3_TRANS_LAYERS=0` (debug): as before.
- **Checked** (headless, rule off / on, `magick compare -fuzz 2%`): the
  patches gone (tutorial 4950-7200, MEDIUM 6116), the cabin seen grey
  through the glass; other changes under 0.2% of a picture (PE attract /
  races: the player car's glass, skid marks); Scud's own frames (pack runs
  c0 / c2 / c4) and MEDIUM's grafted race 6514-6619 unchanged or nearly.
  The window starts and runs. Not checked: the 780M PC.

#### Translucency layers: layer 0 too

- **Translucency layers: layer 0 too** (2026-12-14; the maintainer, on the
  780M PC: on the attract's last corner the cars still show in front of
  the white fence rail and netting right in front of the camera). Not
  "Contour depth" again: at frames ~3720-3750 the rail (viewport 1, 2.1
  units away, tex0 0x0e9838, texture alpha, word 6 bit 17 clear: layer 0)
  is translucent, not contour, so it wrote no depth; the cars behind it
  (viewports 3 and 8, ~60 units) are opaque and covered, but their
  translucent parts, drawn after it, were blended over it: the shadows
  under them (tex0 0x1ec812, layer 1), a black 7f000000 polygon (layer
  0) and the AI cars' glass ("The AI cars' windows", layer 1). MAME
  (frame for frame here, `ref/mame-snap/fen`) shows none of them through
  the rail.
- **The board** (Supermodel `New3D.cpp`, read only): each translucent
  layer is drawn from the opaque depth with depth writes, its nearest
  polygon per pixel kept, layer 0 as well as layer 1. **Ours now**: per
  priority, after the contour pass, layer 0 gets a depth-only pass too
  and then its colour where that depth is met; layer 1 after it as
  before, now tested against layer 0's nearest as well (so the glass and
  shadows behind the rail stay behind it). Layer 0's depth pass counts
  only **its nearly solid texels (alpha >= 0.75**, `pipe_alpha_depth0`,
  model.frag's `DEPTH_ALPHA` specialization constant): with every texel
  (1/32 up), as layer 1, the soft fire, smoke and extinguisher spray of
  the attract's crash hid each other and thinned out; at 0.75 the fire
  keeps its look and the spray is cut only behind solid flames.
  `M3_LAYER0_ALL=1` (debug): layer 0 blended whole, as before;
  `M3_LAYER0_ALPHA=a`: the threshold.
- **Checked** (headless, old against new, `compare -fuzz 3%`): the 80
  attract frames 50-4000: 29 identical; changes in the crash's fire and
  smoke (2450-2950, up to 1700 pixels of 190000) and the fence (3700-3800):
  at 3740 the rail now hides the cars' glass and shadows as MAME's does
  (MAME still shows the skid marks faintly through it: it blends every
  translucent polygon). PE race (21 frames): sparks behind sparks
  hidden. Scud (32 frames of a pack run): 12 identical; the Hornet's
  rear window shows less glare (only its nearest layer-0 glass kept),
  sparks. Not checked: the 780M PC.

#### Translucency layers: layer 0's glass

- **Layer 0's glass counts whole** (2026-12-22; Emergency Call Ambulance, the
  first case's opening, frames ~1285-1335 and 1540-1550: the street behind
  the car's far windows was dark and murky). `M3_PICK` at 195,135 of frame
  1550: two panes of one model (tex0 0x00004b28, flags 0x13007031, own
  alpha 0x9f = 0.62, no texture alpha, both layer 0) at 4.6 and 32.1. The
  0.75 rule above let the near pane count for nothing in the depth pass, so
  both were blended. The board keeps the nearest (Supermodel's picture: clear).
- **Now** (`model.frag`): the 0.75 threshold is only for polygons that use
  their texture's alpha (flags bits 0 and 6: the fire and spray it was made
  for); one see-through by its own colour alone writes depth at any alpha
  from 1/32. It also evens out a flat shadow made of overlapping pieces.
- **Checked**: the tests; Cab603's regress: six races under its limit, RAM the
  same in all; exactness ok. `scudplus` is over it (0.23% at 4200) and **wants a new
  recording** (`regress.sh --accept scudplus` at Cab603's bump): the yellow
  car's far window no longer shows as a white wedge through its windscreen.

#### Translucency layers: solid texels under glass

- **What went wrong** (2026-12-23, Get Bass's regression runs): with layer 0's
  glass counted whole (above), the lake's surface (one colour, alpha 0x8f, no
  texture alpha) hid the mirrored trees and far bank under it: cards of layer
  0 cut out by their texture's alpha, in another viewport of the same
  priority. Up to 10.6% of a picture. `M3_PICK` on a `.pic` showed the pair.
- **The board** (Supermodel, read and run: its HOW TO PLAY shows the trees in
  the water): the wholly solid texels of a card with texture alpha are drawn
  with the opaque polygons, so glass blends over them; only its soft texels
  belong to the layer.
- **Ours**: `pipe_alpha_solid`, drawn with the contour polygons, before layer
  0's depth: layer 0's polygons with texture alpha and an opaque colour, their
  texels from alpha 0.98, blended and writing depth. The soft edge of such a
  card is hidden under glass, as on the board. Layer 1's cards are not in it
  (not needed so far). `M3_NO_SOLID=1` (debug): without.
- **Water a game marks** (`WATER_SURFACE` with `Scene::water` off) keeps the 0.75
  rule: all under it shows (Get Bass's Clear water: the bass's soft fins and tail).
- **Checked**: Cab603's seven races with and without it: RAM the same, at most
  0.08% of a picture changed; the tests; Get Bass's runs: its TECHNICAL 15o.

### A Step 2.x game's light past white (2026-12-23)
- The board does not cap a polygon's light (sun x N.L + ambient) at 1 from Step
  1.5 on (Supermodel, read only). Ours lifts the cap for Step 1.5 memories; for a
  Step 2.x game only if it sets `Real3D::light_past_white` (default off; carried
  by `refresh_from` to the scene thread's copy), because Daytona 2's look with the
  cap was kept by the maintainer (until 2026-12-28: below). `M3_SM_LIGHT=2` still turns it on for any game.
- Found with Emergency Call Ambulance: the patient's picture has sun 1.0 and
  ambient 0.6, so skin is lit up to 1.6; capped, it was plain tan where
  Supermodel's is nearly white. Cab603 does not set it: its races as before
  (six ok, `scudplus` at its known 0.23%).

- 2026-12-28: `SceneExtras::light_past_white` lifts the cap for every Step 2.x memory of a walk, a pack's too (a flag on
  the live board alone would leave a grafted course capped). Cab603's Daytona 2 now uses it: its
  road was half as bright as Supermodel's (Cab603 TECHNICAL "Daytona's light past white").

### A shrunk model's light (2026-12-23)
- A node's matrix may shrink its model; its normals shrink with it, and the
  sun's part of the light (N.L) by as much, unless the node gives the scale (word
  1, bit 0 set: a float, its two low bits masked), by which they are divided
  again. So Supermodel (read only); MAME leaves the normals as the matrix makes
  them and knows no such scale. Ours made every normal unit length.
- `Real3D::shrunk_normals` (default off, a game's choice; carried by
  `refresh_from`): the sun's scale of each vertex (`SceneVertex::probe`) times what is
  left of the normal's length, so both lightings and the highlight take it. Growth is
  not followed: the sun's part stops at full. Fixed shading has no normal: as before.
- Found with Emergency Call Ambulance: a photo shrunk to 0.05 was about three
  times brighter than Supermodel's. Not compared with a real cabinet.

### Contour and the graded format (2026-12-23)
- Contour (header word 6 bit 31) is a one-bit test: a texel is there or not. Texture
  format 7 has 16 levels of alpha. MAME keeps only texels of 0xF8 and up, and so did
  we (`model.frag`, 0.97): a texture whose alpha never reaches 15 is cut away whole.
  Supermodel (read only) makes no contour test in format 7: such a polygon is solid,
  or blended when its translucency mode asks for the texture's alpha.
- `Real3D::graded_contour` (default off, a game's choice; carried by `refresh_from`):
  the contour flag is not set on format 7 polygons (`scene.cpp`), so they also leave
  the pass of translucent contour polygons that writes depth.
- Found with Emergency Call Ambulance: a wet road with alpha 14 of 15 at most, blended on
  one half of a bridge and contour on the other, was missing on the second half.

### 5a. The window's threads (`src/main.cpp`)

#### The game thread

- **The game thread** runs board frames at 57.52 Hz (sleeping when ahead,
  dropping time when 0.25 s behind), copies the keyboard's inputs in (the
  `--press` script over them), hands the 3D scene to the scene thread when a
  display list has ended (below; a pooled `shared_ptr<Scene>`, reused once
  nobody holds it),
  queues the sound, copies the texture sheets (8 MB) under a lock when the
  game changed them (111 times in a 3000-frame race), copies the tile
  memories (`TileMem`, 1.2 MB) and publishes through a triple buffer.

#### The main thread

- **The main thread** polls events and keys, takes the newest frame (none
  new: waits 1 ms), draws the tile layers from the copy
  (`TileGen::draw(TileSrc, ...)`), and has the renderer draw and present
  (`VkRenderer::draw(scene, sheet0, sheet1, changed, ui)`).

#### The tile layers, faster

- **The tile layers, faster** (pixel-identical: 21 race frames and four
  2D-heavy attract frames compared with the old drawing): the palette made
  into an RGBA table once per draw, each 8-pixel tile's word and pattern
  row fetched once, rows with an empty stencil skipped. ~8 ms -> ~2.2 ms a
  picture at 960x540 on this laptop.

#### Measured

- **Measured** (this laptop, 2 cores / 4 threads, a 3000-frame scripted
  race at 960x540): one thread 85%; two threads 84-90%: the game thread is
  the limit (board ~14 ms a frame with sound, scene ~3 ms, against 17.4).
  Headless, one thread: 127% with sound, 139% without (`--press` race).
  The board's time is the PowerPC interpreter: stage 5.

#### The scene thread (2026-12-11, Android phase 5b)

- **The 3D scene is built on a thread of its own** (`scene`; `src/main.cpp`).
  At a display list's end the game thread fills the `Scene`'s own fields
  from the board (dome, objects, toy cars, mirror, lap board), as before.
  It brings a copy of the Real3D's memories up to date and leaves both in
  a one-job mailbox; a newer job replaces one not yet taken. The scene
  thread builds the scene, and the game thread publishes the newest built
  one with each frame's tiles. So the 3D trails the 2D layers by one board
  frame (17 ms; not seen in the pictures compared). `M3_SCENE_INLINE=1`
  builds on the game thread as before.
- **Only the changed pages are copied**: `Real3D` keeps a stamp per 4 KB
  page of culling RAM, display list RAM and polygon RAM, set at the board's
  four write places (the CPU's writes at 0x8e / 0x98, the DMA to 0x8c /
  0x8e / 0x98; `power_on` stamps all). `Real3D::scene_copy()` is a copy
  without texture memories; `refresh_from(live)` copies the pages whose
  stamps differ and raises the live stamp, so later writes differ from
  every copy. Copies come from a pool (free when nobody else holds them).
  The board never reads the stamps: the recompiler is still exact
  (`jit_exact.sh 3000`).
- **Measured on this laptop** (PE BEGINNER race with the autopilot): ~100 KB
  copied a frame (422 MB over 4200 frames), which is 0.2 s of the game
  thread in all, against 13.8 s of scene building there before.
- **At the board's restart** (power on, another set) the game thread waits
  for the scene thread to be idle and drops its job and its newest scene.

#### Profiling

- **Profiling** (no perf here): gprof from `build-prof/` (CLAUDE.md), and
  `cab603_headless --insn-hist FRAME` (the PC every 1009 instructions run, by
  256-byte block). A race runs ~790k PowerPC instructions a frame after
  the poll skip; ~88% of the time is the interpreter (fetch, `step`,
  `tick`). The game reads the RTC often: `localtime_r` on every read was
  2.6%; now worked out once per second (race headless 139% -> 152%,
  no sound).
- The interpreter loop: `tick(1)` inline (no division), fetch through the
  last page used (checked against the page table), debug hooks behind one
  flag, the last poll-loop verdict cached: 152% -> 155% only. Checked
  exact: PC file and RAM equal with and without the poll skip and against
  the previous build (1200 frames). Most of the cost is decoding and
  dispatching each instruction (~12 ns each here): the next big step is
  pre-decoded blocks or the recompiler.
- `cab603 --unthrottled`: game frames as fast as they run (tests).

### 5b. Motion smoothing (stage 8; `scene_between` in `src/core/video/scene.cpp`, `src/main.cpp`)

The board makes 57.52 pictures a second; screens refresh at 60, 120, 144 Hz.

#### Each model drawn is an instance

- **Each model drawn is an instance** (`Scene::instances`): a key (the
  viewport's address and priority, the culling node holding the model, the
  model's address), its model-to-view matrix, its vertex ranges. Between
  consecutive scenes the keys match almost wholly (race: 1912 of 1936,
  1816 of 1836; attract 26/26, 107/107): the game keeps its culling nodes
  in place from frame to frame, so the node address identifies an object.
  A key drawn more than once is matched to the nearest untaken instance
  of that key in the earlier scene (view-space translation, up to 64
  looked at; was: in turn, which slid Scud BEGINNER DAY's bridge lamps
  across the road, Cab603's TECHNICAL 15 "The bridge lamps").

#### A picture a fraction t from scene A to B

- **A picture a fraction t from scene A to B**: each instance of B found in
  A has its vertices (already in view space) moved by inverse(M_B) *
  lerp(M_A, M_B, t) (row vectors); new instances stay as in B. Lighting,
  colours, textures and the viewports are B's. A jump (translation changed
  by over 35% of its distance from the eye) is not moved; when over half a
  viewport's matched instances jump (a camera cut) the whole viewport is
  drawn as B.

#### A part that only turned too far

- **A part that only turned too far** (the 3x3 part changed by over 35%,
  the translation not: the tyres, which spin up to ~250 degrees a frame at
  race speed, about their own x axis, their place steady on the car) keeps
  B's rotation and still has its place moved (lerp of the translation).
  Before 2026-12-02 these were drawn as B while their car was drawn part
  way: the tyre sat up to a frame's motion off its car, over the body's sill
  (the maintainer's report: "wheels drew in front of the car body in parts").
  Found with `M3_SMOOTH_T=0.5` against the binary before, attract race
  frame 2060 (`M3_PRINT_SMOOTH` counts them: 11-31 a race frame, ~1.5% of
  instances; the player car's four tyres among them). The tyre's doubled
  lower edge is the game's (in the plain frames too). The plain (unsmoothed)
  attract race was compared with MAME snapshots every 10-20 frames, 1350-3600
  (`ref/mame-snap/wh*`): the cars' wheels and bodies agree everywhere (the
  close-up's black wheel well above the tyre is in MAME too). That attract
  ran frame for frame with ours there (same frame numbers), unlike race runs.
  Duplicate keys matched in turn were checked against the nearest of the
  same key over the attract: no wrong match that escapes the jump test. Checked with `cab603_headless`
  `M3_SMOOTH_T` (debug: shots drawn that fraction from the scene before):
  t=0 draws the frame before (differences only at sub-pixel edges, the 2D
  and the tyres' spin), t=0.5 in between, no cracks between a car's parts.

#### Shards in the road

- **Shards in the road: new instances placed by the camera's motion
  (fixed 2026-12-04)**: the maintainer saw thin pieces of road flicker out for a
  moment (see-through), first in Scud Race Plus on the 780M PC, then on Scud's
  courses in Daytona 2. Cause: an instance **new** in a scene (no key match
  in the one before: a road section come into the list, a pack sample
  switched, a level of detail) or **jumped** was drawn at the new frame's
  place while its matched neighbours were drawn part way, so the road
  parted for one refresh. Reproduced headless on Scud's MEDIUM in Daytona 2
  (`--scud-course 1 --drive 2900`, `M3_SMOOTH_T=0.5`, shots every 20
  frames 4000-5200): blue bars of sky across the road at 4160, 4940, 5060
  (up to 2% of the picture). Fix (`scene_between`): for still scenery
  inv(M_B) * M_A is the camera's motion, the same for every instance of a
  viewport whatever its own matrix; the commonest one among a viewport's
  matched instances (sampled ~32, tolerance 2e-3; used only when over half
  agree) gives each new or jumped instance its place in the frame before
  (M_B * K), and it is then moved part way like the rest. With it those
  frames are whole. A moving object that is new lags only a fraction of its
  own frame's motion. Scud Race Plus's own race (EXPERT start, 3400-4400):
  only the torches' fire differs (animated, new instances each frame);
  there were no road gaps in that stretch either way. `M3_PRINT_SMOOTH`
  counts the placed (4-264 a frame on MEDIUM); `M3_SMOOTH_NO_PLACE`
  (debug) draws them as before. Not seen in the window (smoothing is off
  with `--unthrottled`); the maintainer checks on the 780M PC.

#### Smoothing: far cars warped

- **Seen** (2026-12-22, the maintainer on the SER8): cars in a distant corner vanish for a
  moment or warp forwards. Two things. **The game's own**: in Daytona 2 cars past ~120 units
  leave the display list for 1-14 frames and come back (13 times in one PE race of 1600
  frames, 5 in BotE; nothing drawn within 4 units of the car's place in RAM, which moves on
  smoothly); left alone. **Ours**: the 12-unit unpairing limit needs the
  viewport's camera motion, told by its still scenery; the cars' viewports hold none, so
  **their pairs were never checked**. Far cars share models (in 1346 of 2291 pictures two did):
  as one left or came back, the other was paired with its place and drawn 7-33 units off for a refresh.
- **Now**: a priority-0 viewport without still scenery borrows the fullest one's camera
  motion, if by it at least half its pairs moved under 4 units (a car at 310 km/h moves 1.5).
  Pairs over 4 are paired again by the place in the world, or left unpaired; what has no pair
  there (a car come back, another level of detail) moves as its nearest neighbour that did not turn.
  `M3_SMOOTH_NO_BORROW=1` (debug): as before.
- **Checked**: PE, 1300 in-between pictures: 67,158 pairs of car models, all 1-2 units (before: up
  to 33); 54 pictures differ. The flagman on the gantry (4139) no longer jumps out from behind his flag.
  Cost: none measured (1.77 ms against 1.76, laptop).

#### Smoothing: the player car's wheels swapped

- **Smoothing: the player car's wheels swapped** (2026-12-14; the
  maintainer: in the attract, just after the green flag, the player car
  seen from the side in the pack has a wheel drawn wrong, "in front of
  the body", flickering on and off). Seen in the window with the
  maintainer's saves (frames 1687-1716, the yellow #41 beside #32 and
  #31): a second tyre beside the front wheel in about half the pictures;
  none with smoothing off. Headless, PE attract with MAME's SINGLE EEPROM
  (`M3_SMOOTH_T=0.5`, frames 1730-1770): the same at 1730.
- **Why**: the player car's wheels are one model per side (keys
  0x99d4f1e4 / 0x99d4f1d0 in viewport 8, the body 0x99d287.. once), two
  instances each, front and rear. `scene_between` matched a key's
  instances to the previous frame's by nearest place on the screen; with
  the camera passing the car that put the front wheel with the rear one
  (`M3_PRINT_SMOOTH_FAR`: "2.8 in the world", one wheelbase, under the
  12-unit unpairing limit), and the in-between picture drew a wheel
  between the axles. Its rotation is the new frame's (it turns too fast:
  "A part that only turned too far"), so it looked like a second tyre.
- **Now**: after the first matching, each key drawn 2-8 times in both
  frames is matched again by where each instance would have been in the
  frame before moving with the nearest thing drawn once in both frames
  within 4 units (the car's body): its prev matrix predicted as cur x
  inv(body cur) x body prev, the group's prev instances handed out nearest
  first. No such neighbour: as before. `M3_SMOOTH_NO_REMATCH=1` (debug):
  the old matching; `M3_PRINT_SMOOTH_VP=N` (debug): each instance of
  viewport N, matched or not, turned, whether its viewport has a camera
  motion. Cost (`M3_PRINT_SMOOTH`): ~0.5 ms of ~1.8 ms a picture's
  smoothing on this laptop (2025 instances: sorted key lists, a scan of
  the ~1850 once-drawn places for ~80 repeated instances).
- **Checked**: the window with the maintainer's saves, 1687-1716: the
  wheels whole in every shot; headless 1730-1770 every 2nd frame; the
  attract 1300-4000 every 100 frames against `M3_SMOOTH_NO_REMATCH`: 24
  of 28 pictures identical, the other 4 differ only at the player car's
  wheels. Not checked: the 780M PC, Scud's packs (their repeated lamps
  have still neighbours: the prediction is then the camera's motion).

#### Smoothing: a flattened shadow

- **Seen** (2026-12-23, the maintainer, Emergency Call Ambulance from outside): the ambulance's shadow jumped
  about under it, or was gone. Only in the pictures between (`M3_SMOOTH_T=0.5`); the plain ones are steady.
- **Why**: the game presses the shadow onto the road with a matrix whose three axes lie in one plane.
  It has no inverse; ours came from the rounding (the limit was a determinant of 1e-12).
- **Now** (`motion`): under a thousandth of its axes' lengths multiplied, the plane's normal stands in for
  the axis the other two span best without. All of the model lies in that plane, so nothing is lost.

#### Smoothing: a new model each picture

- **Seen** (same day): a boy's head moved about in a driving car. The game draws an animated head,
  and its walkers, as another model on another node each picture: no key pair, so they were placed by the camera's
  motion as still scenery is, half a picture's drive (17 cm) off.
- **Now**: what has no pair takes one of the unpaired within 8 places in the list of its matched neighbour's pair:
  the nearest to where it would have been moving with that neighbour, or standing still, within 0.2 m.
  The first try, the next in the list within 2 m, paired switched lamps with the lamp beside them.
  `M3_SMOOTH_NO_TURN=1` (debug): as before.

#### Smoothing: a line of pieces

- A HUD graph (the heart's trace) is drawn in pieces, each in the colour of its age: the colours move along it, the
  pieces do not. Paired by colour, the line broke into dashes. A priority 3 key drawn more than once
  in either picture is drawn as it is.

#### Smoothing: the rivals' wheels taken for a cut

- (2026-12-26) A viewport with over half its matched models jumping counts as a camera cut and is drawn as the newer
  frame. A tyre at speed turns too far in a frame and counts as a jump, and the rivals' viewport is mostly tyres: with a few
  near rivals the rule was met frame after frame (PE BEGINNER 4000, 4002, 4004, not 4006), and all of them stood at the newer frame's place
  while the road and the player's car were drawn between. Found by motion blur, which gave them the road's motion.
- Cure: a viewport whose pairs fit the main camera's motion (`borrowed`) was not cut (`was_cut` in `scene_between`).
  Seen at `M3_SMOOTH_T=0.01`: the two rivals ahead now stand where the frame before had them; 4006 was right before and after.

#### Smoothing: a burnout taken for a cut

- (2026-12-30, the maintainer's report on the SER8: with motion blur on, the player's car smears as its tyres burn or it hits a wall) The player's
  viewport has its own steady motion (its body's parts agree), so it never borrowed the camera's, and the rule above did not cover it. With smoke
  and sparks 22-26 of its 37-41 matched models jump: a cut, by the count. The car was then drawn as the newer frame, and motion blur, which leaves out
  a cut viewport's movers, gave it the road's motion.
- Cure: every viewport of the first priority is asked whether half its pairs fit the main camera's motion (`steady`), and one that does was not cut.
  `M3_SMOOTH_NO_STEADY=1`: as before. A test: "smooth burnout". Seen on a grafted Scud course (`--scud-course 2`, `M3_DRIVE_OFFSET=-7`, 3860-3900).

#### Smoothing: a car close past the eye

- (2026-12-26, the maintainer's report: the Porsche's wheels in front of its body in Scud's SUPER BEGINNER attract, on the SER8) A pair whose
  place changed by over 35% of its distance from the eye is no pair. As a car sweeps past the camera its near wheels do that and its body, whose origin
  is further off, does not: the wheels took the camera's motion and stood up to 1.4 m off the car, or were missing from it, for a picture
  between (`--data data/scudplus`, `M3_SMOOTH_T=0.5`, frames 1527, 1531, 1532; the plain frames are right).
- Cure (`leapt` in `scene_between`): such a pair is kept if the nearest thing that moved plainly (4 m at most, same priority) says it was within 0.3 m
  of there the frame before. At a camera cut nothing near moved plainly, so it stays a cut. `M3_SMOOTH_NO_NEAR=1`: as before. A test: "smooth near".
- Found by measuring each small part's shift against its car's on every attract frame 851-2500, not by eye: three frames of 1650.

#### Smoothing: a world of another scale

- The limits (12 and 4 a picture, a wheel's 4 to its car) are metres, as Daytona's units are.
  `Real3D::units_per_metre` (1 unless a game says; carried by `refresh_from` to `Scene::unit`) scales them.
- The 12 m limit counts only if the thing moved as far for the eye too: a plane the camera flies beside
  goes 20 m a picture in the world and was drawn a third of the screen off.
- **Checked** (all four): 116 pictures between, over the whole of Emergency Call Ambulance: pixels like neither
  neighbour 1.51% to 0.57% on average (what is left: fire, tumbling cones, a light switched on). Cab603, PE and
  MEDIUM: the same score, up to 0.4% of a picture changed (flags, leaves, a sign). Plain pictures
  the same to the byte. `core603_tests smooth_between`. Open, small: a cloud right before the eye jumps for one picture.

#### When

- **When** (the window, `Settings::smooth`, "Smooth motion", on by
  default; off with `--unthrottled` and `M3_NO_SMOOTH`, debug): the picture
  thread keeps the last three different scenes with the time each was
  handed over, draws at every refresh (FIFO present), and shows the moment
  one frame (1/57.52 s) before now, between the two scenes either side of
  it. The 2D layers are drawn only when a new frame comes. Measured
  (`M3_PRINT_SMOOTH_T`, debug; this laptop at 60 Hz, attract race, 1145
  presents): the shown game time per present against 16.7 ms had sd 6.3 ms
  without smoothing (the 57.5/60 beat: a repeated or skipped frame) and
  3.0 ms with it (the draw-time clock itself jitters ~2.3 ms). Timing by
  the arcade's clock instead (the time a frame was due) was worse here
  (the board runs up to 90 ms behind it on this laptop during the boot's
  compiling) unless 35-60 ms late. The cost: about a frame of delay; the
  board's speed unchanged (same late frames with it on or off).
- Not checked: a 120/144 Hz screen (none here), the 780M PC.

### 5c. A modern look, kept close to the arcade (Settings; `model.frag`)

The maintainer's 780M PC report asked for better lighting and a more HD picture,
"not crazy". Each step is a Settings choice beside the arcade's look.

#### Lighting: Enhanced

- **Lighting: Enhanced** (`Settings::lighting` 1, the default;
  `RenderSettings::lighting`, `M3_LIGHTING=0|1` debug). Before (Arcade,
  0): the sun's diffuse light worked out at the vertices and interpolated,
  no specular, as MAME draws it. Enhanced: the same light per pixel from
  the interpolated normal (`SceneVertex::normal`, view space; rotated too
  by motion smoothing), and the **Real3D's own specular highlight**,
  which MAME lacks and our walker ignored. The polygon header holds it
  (fields as Supermodel's New3D reads them, read only, our own code):
  word 0 bit 7 turns it on (the same bit makes fixed shading's value
  unsigned, as we already had), word 0 bits 26-31 the coefficient
  (/63), word 6 bits 5-6 the shininess. Smooth-shaded polygons: max(N.L,
  0) to the power 8/16/32/64 times 1.6/1.6/2.4/3.2 by shininess;
  flat: the sun reflected about the face, its z (towards the eye); times
  the coefficient and the sun's intensity, added to the colour (on
  polygons see-through by their own colour it raises the alpha too: glass
  shows the shine; see "The highlight on a clear texture").
  Flags bits 15-25 in `SceneVertex` (specular, shininess, coefficient,
  lit by the sun, smooth). The diffuse light keeps our clamps (N.L >= 0;
  light at most 1). Seen: the cars' roofs, sides and headlights and the
  windscreens catch the sun (car select, rolling start, race, attract);
  track and scenery unchanged (no specular asked). Not compared with the
  real cabinet.

#### The highlight on a clear texture

- **The highlight on a clear texture** (2026-12-22). A game's words, white
  cards in format 7 (4444) with alpha 0 round the letters, stood in white
  boxes. The cards ask for the highlight and are flat, so it is even over the
  whole card, and `model.frag` let it raise every translucent pixel's alpha.
  Now, as Supermodel reads the board (read only): a pixel clear by its texture
  (alpha under 1/32) is dropped before the highlight is added, and the
  highlight raises the alpha only on a polygon see-through by its own colour
  (glass), not by its texture's alpha alone; its light is still added to the
  colour. Arcade lighting has no highlight, so no boxes there before either.

#### Textures: Smooth

- **Textures: Smooth** (`Settings::texture_filter` 1, the default;
  `M3_TEX_FILTER=0|1` debug). The arcade's filter is bilinear only, with
  no mipmaps (as MAME): far away, a pixel covers many texels, so the
  crowds, fences, grass and road stripes shimmer and break into dots.
  (Since 2027-01-02 the game's own smaller copies are read too, and the
  averaging starts at 2 texels: 5y.) The shader measures the
  pixel's footprint in texels (`dFdx`/`dFdy` of the texel coordinates)
  and, past 1.25 texels, averages point samples spread over it (as many
  as its sides are long, at most 8 a side and 16 in all: a box filter),
  colours weighted by alpha; alpha-tested polygons keep the alpha test on
  the pixel's own bilinear sample. Seen (race, `out/lt` crops): the crowd
  less noisy, the fence wires joined, grass smooth; cars and near
  textures unchanged. Bilinear samples in the footprint looked the same
  and cost 4x. Timed (`cab603_headless` `M3_DRAW_REPEAT=N`, debug: N draws
  with read back; this laptop's HD 620, 1920x1080, race): 15.9 ms a
  picture arcade, 20.8 ms smooth (bilinear samples: 33.8); enhanced
  lighting +0.7 ms.

#### Textures: Sharp

- **Textures: Sharp** (`texture_filter` 2, `M3_TEX_FILTER=2`): Smooth, and
  where a texel covers 2 pixels or more (close cars, decals, the 3D HUD
  boards: at 1080p most near things) the texture upscaled in the shader:
  a Catmull-Rom bicubic over the 4x4 texels round the point (the 4 corner
  taps dropped, weights under 0.5%, each row renormalised), held within
  the nearest 2x2's range (no dark/bright rings), blended in from 2 to 3
  pixels a texel. Taps past an edge the polygon does not blend across are
  clamped to the nearer texel's own repeat (as the bilinear's rule): no
  seams (sky panels checked, `out/sky` f02400). Seen (`out/at3` f03300,
  `out/lt` f02000, `out/sky`, 1080p): the 41 on the car, Tinvalley and the
  sponsor decals, the POSITION digits crisper; no change far away. Gain
  mild: the art is painted and soft-edged, the steps of its edges stay.
  Cost on the HD 620, 1080p, 4x: 16.8 -> 32.1 ms (car select), 25.3 ->
  44.7 (race): the fetches themselves (the code untaken costs nothing;
  wrapping once a row/column instead of a tap gained nothing). Hence an
  option, not the default.
  **Tried, dropped**: an xBR level-1 pass (pixel-art corner cuts) on top:
  on this art it speckles soft outlines (the 41's shadow) and blots the
  road. **Not done, judged not worth it**: AI upscaling (ESRGAN-like) of
  decoded textures: nothing may ship, so it would run on the player's
  machine (a net, its weights, seconds a sheet), on textures the game
  uploads while it runs, decoded per polygon format into a stored RGBA
  copy (4 pages of 2048x2048 at 2x: 256 MB) beside the raw sheets.

#### Anti-aliasing

- **Anti-aliasing** (`Settings::msaa` 1/2/4/8, default 4;
  `RenderSettings::msaa`, `M3_MSAA=N` debug). The game's pass (layers, 3D,
  menus over the game) draws into a multisampled colour target, averaged
  into the picture at the pass's end (dynamic rendering's resolve), with
  a multisampled depth buffer; its pipelines are built at that sample
  count and built again when it changes (`set_output`; the menu's
  background pass stays single-sampled). The count is the most the GPU
  allows for colour and depth up to the one asked for. The 2D layers are
  unchanged (each pixel's samples alike). Alpha-tested polygons
  (fences, flags) are smoothed by **alpha to coverage** (opaque pipeline,
  multisampled only): the test against 0.97 becomes a coverage ramp about
  a pixel wide around it (`fwidth` of the alpha), the share of samples
  drawn; translucent ones keep the plain test. The fence wires soften a
  little (`out/lt` c7); no cost measured. Timed (as above, with smooth textures): off 20.6
  ms, 4x 26.0, 8x 37.5 a 1080p picture on the HD 620. Seen: the cars'
  outlines and the roll cage smooth; the HUD as before. Checked in the
  window: 2x from the settings file, then 4x/8x/off from the menu.

#### The headless tool's pictures

- **The headless tool's pictures** use `RenderSettings`' defaults: the
  enhanced look and 4x. `M3_LIGHTING=0 M3_TEX_FILTER=0 M3_MSAA=1` draws the
  arcade's (the look before stage 8's 5c, for comparisons with old shots).

#### Bloom

- **Bloom** (lighting 4a, 2026-12-07; `src/core/video/bloom.cpp`,
  `shaders/bloom.*`; Settings > Bloom, **off by default** since 2026-12-22 (the maintainer; on from 2026-12-07 till then; a saved `bloom = 1` stays on); headless
  `--bloom`): a glow round the brightest things. `model.frag` writes a
  glow mask as a second colour output (R8 `glow`, `glow_ms` resolved into
  it with MSAA; alpha the polygon's own, so translucent polygons blend
  their glow as their colour): self-lit polygons (flag 28 clear) by luma,
  `smoothstep(0.75, 1.05)`; lit ones by the light beyond white,
  `smoothstep(1.05, 1.55, max(r,g,b))` (the uncapped Step 1.5 sun, sparks,
  flame light, specular glints); times `1 - fog`. Only viewports covering
  the 4:3 picture's width glow: the 3D speedometer (a small viewport of
  its own) glowed as one white blob before that rule. With bloom on the
  frame is two passes: A (tile layer 0 + the 3D, two targets), then the
  chain (prefilter `colour * glow` at a quarter of the size, 4 bilinear
  taps; 4 halvings with the 13-tap "dual filter" weights; back up with a
  3x3 tent added level to level), then B (1 sample, no depth: the top
  level added once with one bilinear tap, times strength / 5 levels; then
  layer 1, the HUD, and the UI with `pipe_layer_1x` / `pipe_ui_1x`). Off:
  the single pass with the old pipelines (a pass's attachment count must
  match its pipelines', and a null second attachment needs
  `dynamicRenderingUnusedAttachments`: so two pipeline sets, not one).
  Bloom off draws exactly the pictures of the build before (0 pixels
  differ, `magick compare`: MEDIUM hall, BEGINNER NIGHT start, PE BEGINNER).
  Tuning (pictures): the levels summed at strength 1 (no mean) washed the
  flames white; self-lit threshold 0.6 hazed BEGINNER NIGHT's pale lit
  building whole, 0.75 keeps it to its lamps; strength 2 too much. Daylight
  courses (PE's own, Scud BEGINNER DAY) barely change.
  **Cost** (HD 620, hall frame, 1920x1080 wide, `M3_DRAW_REPEAT=100`, read
  back included; steady to 0.2 ms over 3 runs): MSAA 4 27.6 ms off, 31.7
  on (+4.1); MSAA 1 21.0 / 26.2. Of that, the second target ~2.5 ms (with
  MSAA 1 too: the second write per fragment over the hall's overdraw, not
  the multisampled memory), the split pass + chain + composite ~2 ms (a
  half-size chain and a 9-tap full-size composite were 1.4 ms more). Over
  the plan's 1.5 ms, first off by default; the maintainer liked it on the 780M PC (2026-12-07): on by default until 2026-12-22 (`ui::Settings`; the headless tool's too since 2026-12-24, the maintainer's word: no bloom in videos; a game's reference pictures made before with neither flag need `--bloom`, or making again: Reel603's regress). Debug: `M3_BLOOM_STRENGTH=K`,
  `M3_BLOOM_SELF=0.75`, `M3_BLOOM_LIT=0.05` (model.frag's push `lights.z/w`).
  Not done: a cheaper mask (the glow in the colour's alpha would need
  alpha-to-coverage replaced and dual-source blending).

#### A game's own bloom (2026-12-22)

- `SceneViewport::glow_self`: the luma from which self-lit colours glow in
  that viewport (0, the default: the renderer's 0.75; negative: nothing in
  it glows), set by a game in `SceneExtras::built`. Why: a game whose world
  holds a large, pale, self-lit surface (a lake) is whitened whole at 0.75,
  and a 3D HUD in a full-size viewport escapes the "only the 4:3 picture's
  width" rule. `M3_BLOOM_SELF` goes over a game's value, not over "nothing".
- The lines under Settings' Lighting, Bloom, Music and Effects are the
  game's to word: `ui::ProgramText::lighting_help`, `bloom_help`,
  `music_help`, `effects_help` (the defaults: the racing words of before).

### 5e. The water pass (2026-12-22; `video/water.cpp`, `shaders/water.frag`, `Scene::water`)
- For a game whose reflection is the world drawn mirrored below a translucent
  surface: **the picture just before the surface is the reflection**, so a
  copy of it, bent by ripples, needs no second render of the world.
- The game sets `Scene::water` in `SceneExtras::built`, flags the surface's
  polygons `WATER_SURFACE` (bit 30; translucent, layer 0) with their place on
  the lake in the vertices' `probe`, and may flag opaque polygons
  `WATER_UNDER` (bit 31): under the water, not part of the reflection. The
  first opaque vertex of a viewport decides for the viewport's pipeline, so
  flag whole viewports. One viewport a frame may hold water (one buffer a frame in work: 5l).
- `VkRenderer::draw` ends the 3D's pass before the water (`pass_break`, 5h), copies the resolved
  picture, makes the depth a read-only texture that is still tested against,
  draws the water without blending, and takes the pass up again. Targets are
  stored between the passes only in a frame that has water.
- **Made with the first scene that has water** (`make_water`: the targets and
  pipelines again): a game without it draws as before. No depth textures at
  the sample count: the surface is drawn as any translucent polygon.
- `water.frag`: the slope of four gradient-noise waves, each fading out where
  it is too short for the pixel; the reflected ray followed into the mirrored
  world as far as the depth seen there (so a post's reflection stays joined
  to it at the waterline); a sample nearer than the surface is refused;
  Schlick's curve between two given ends; glints.
- `WATER_UNDER` is marked by alpha 0.25 in the picture (`model.frag`), so its
  pipeline has no alpha to coverage. Such things bend a little only.
- `scene_between` goes between the two times: the ripples smooth too.
- `texel.glsl`: the texel decoding shared by `model.frag` and `water.frag`.
- `M3_WATER_PLAIN=1` (debug): the surface as `model.frag` draws it, to check
  the pass alone: without bloom mean difference 0.0007 % (1 sample) and
  0.03 % (4), the same on the Vulkan 1.1 path. (With bloom the water does not
  add its own glow, by intent.) The validation layers say nothing new.
- GPU time, HD 620, 1920x1080, one frame: 1 sample 22.1 ms without, 21.8 with
  (noise); 4 samples 28.3 and 32.8.

### 5f. Cards of words over a photograph, wide (2026-12-22; `picture_sides` in `video/tilegen.cpp`)

- Get Bass's area cards (AREA 1 LODGE, CLEAR WEIGHT) are one tile layer:
  photograph, bars and words. `picture_sides` made their sides by mirroring,
  so words came out backwards at the edges, and took pale clouds for a
  chequered band (torn white strips).
- **No chequer** when no repeat agrees (>= 0.5; a true one >= 0.79) or no
  true chequer fits half the votes: Daytona 2's GENTLEMEN fits 24287 of
  24541, the three cards 10-17% (CAPE's repeat agrees 0.84 by chance, so
  both tests are needed).
- **A card**: no chequer, at least `CARD_COLOURS` (700) colours (the cards
  871-1070), and a bar at an edge (`extend_bars`: 16 or more lines whose 12
  edge pixels are near one strong colour; the bars are dithered from two
  blues). Its bars go on out to the sides, the photograph is mirrored to and
  fro over its outer 88 columns only (the bars end 89 from the edge), no
  light fills.
- Checked: the three cards at 16:9 and 21:9; 26 of Cab603's saved pictures
  redrawn byte-equal, GENTLEMEN with its chequer among them. Cab603's own
  `regress` not run.

### 5g. A photograph with a hole for its logo, wide (2026-12-22; `photo_sides` in `video/tilegen.cpp`)

- Get Bass's title photograph (layer 2, 3320 colours) has a white shape where
  the logo of the layer above goes. `hidden_columns_odd` compares means only
  and missed it on the first title (frame 4500): the sides showed the map's
  16 junk columns, then the photograph again with the white shape; on the
  second (8200) `picture_sides` mirrored the shape into view.
- **The joins** are measured: the step from the picture to the hidden columns
  against the steps between its own columns at that edge. The title: 126 and
  122 against 3 and 6; the same game's sky, which does go on: 21 against 21.
- **The sides**: each line mirrored to and fro only as far in as the hole (a
  flat colour over 5% of the picture, not touching the edge), the nearest of
  the 6 lines each way. Made up: the trees and the boat come again.
- **Where the hole comes to within 24 columns of the edge** (the English
  title, SEGA BASS FISHING; 3 lines more for its soft outline): the good lines
  above and below turned over, blended over 16 lines in the middle. The lines
  from the top whose edge has the hole's colour are a white sky, left alone.
- The layers drawn over such a photograph in the same pass show once: the
  second title's last 45 frames have the logo's layer below the 3D too, and its
  underline came again beside it.
- Used for a layer whose joins are broken, or (odd hidden columns) one with
  such a hole on an eighth of its lines. The area cards are as before; so are 53
  wide pictures of Cab603 (attract to race, the colour offsets off).
  `M3_PRINT_SIDES=1` prints the numbers.

### 5h. The renderer's groundwork for effects (2026-12-22; `VkRenderer::draw`)

#### Numbers beyond the push constants

- The model shaders' push constants were full (128 bytes, the least Vulkan
  promises). A uniform buffer stands beside them: set 0, binding 3, one
  `ViewData` a viewport (`model.frag`'s `View`), reached by a dynamic offset,
  written as the viewport is drawn (one buffer a frame in work: 5l).
- The spotlight's 10 numbers moved there; the push constants are 96 bytes
  (`MODEL_PC_BYTES`). A new per-viewport number goes into `ViewData`.
- Every bind of the set needs the offset (`view_at`; `view0` for the layers).

#### The 3D's pass in parts

- `pass_break(read_depth, copy)` in `draw` ends the 3D's pass and takes it up
  again, the depth a read-only texture or an attachment to write; `copy` is
  the water's (5e). The targets are stored only in a frame that breaks.
- **"Opaque done"** (`mark_opaque_done`): the first priority's opaque polygons
  of every viewport drawn, nothing translucent yet. Nothing is drawn there yet.
- `M3_SPLIT_3D=1` (debug): the pass is broken there all the same (depth
  readable, then back). It must change no byte of the picture.
- **The resolve was the break's cost.** At 4x MSAA with bloom each part
  averaged both multisampled targets at its end, and two breaks cost
  3.2-3.5 ms (HD 620, 1920x1080 wide, three race frames). Averaged only by
  the parts that need it (the last, and the one before the water's copy): the
  split is within 0.2 ms of the unbroken pass, on both Vulkan paths. So an
  effect that reads the picture so far, not only the depth, pays for a resolve.

#### The GPU's time by pass

- `M3_LOG_GPU_TIME=1` gives, beside the whole, each part's: uploads (and the
  menus' background), opaque, the rest of the 3D, bloom, HUD and menus
  (`GpuMark`, `gt_mark`: a new pass gets its own). A window's second line
  every 5 s; `draw: by pass:` with `M3_DRAW_REPEAT`.
- On a tile-based GPU (phones) the marks inside one pass are not to be
  trusted: the driver may put them at the pass's end.
- The same machine and size, defaults (4x MSAA, smooth, bloom), ms:

  | Frame | Uploads | Opaque | Rest of the 3D | Bloom | HUD, menus | Whole |
  |---|---|---|---|---|---|---|
  | Daytona 2 PE, BEGINNER | 0.51 | 14.7 | 4.6 | 2.6 | 0.45 | 22.8 |
  | Battle on the Edge, BEGINNER | 0.51 | 16.5 | 6.5 | 2.9 | 0.45 | 26.8 |
  | a Scud MEDIUM pack | 0.51 | 12.8 | 9.0 | 2.7 | 0.45 | 25.5 |

  The opaque polygons are half to two thirds. The groundwork itself costs
  nothing (within 1% of the build before).

### 5i. The 3D's own resolution (2026-12-22; `video/scale.cpp`, `shaders/scale.frag`, `VkRenderer::draw`)

Settings > 3D resolution (`scale_3d` in settings.ini, percent: 50, 67, 75, 85,
100, 125, 150, 200; `RenderSettings::scale_3d`; `M3_SCALE_3D=P`, debug). 100, the
default, draws exactly as before (none of this exists then). "Resolution"
(`render_height`) is the whole picture's lines; this is the 3D's within it.

#### What is drawn where

- **The world** (the layer below, priorities 0-2, the glow mask, the depth, the
  water's copy) into `color_3d`, `w3` x `h3`. `size_3d` holds it to what the GPU's
  images may be and, above 100%, to a quarter of its largest memory heap.
- **Brought to the output's size** by `scale.frag`, bloom's glow added in the
  same step: enlarged by Catmull-Rom in 5 bilinear taps held between the
  taps' least and most (no bright lines beside edges); reduced by 4 bilinear taps
  over the output pixel's area (at 200% the mean of its 2x2 pixels).
- **The HUD's 3D** (priority 3: dials, the course map) after it at the output's
  size, with the player's anti-aliasing. The HUD's viewports are often the whole
  screen with a dial in a corner, so each one's box is measured from its
  polygons (`covered`), boxes that touch are joined, and each lot is a pass over
  its own box: the enlarged picture again, multisampled, then the polygons.
  `M3_PRINT_HUD_LOTS=1` prints them. Judged by the viewport's size alone, the
  map stayed in the world's pass and was jagged at 50%.
- **On AMD's own driver** (`VK_DRIVER_ID_AMD_PROPRIETARY`, `_OPEN_SOURCE`), with anti-aliasing, the HUD's 3D is drawn apart
  (`hud_over`, 2026-12-29; `M3_HUD_OVER=1` / `0` on any driver): over nothing into `hud_ms`, averaged into `hud_1x`, then laid on the
  picture in the one-sample pass (`scale.frag` mode 3, `pipe_scale_over`), box by box. The target's alpha is the share of what is behind
  that still shows: cleared to 1, 0 where an opaque polygon is, times 1 - a under a translucent one (the `hud_apart` pipelines). What is
  behind is one colour a pixel, so the result is the same: 1 level of 255 at most (PE's selects and race, blur on and 3D at 67%, 4x);
  the Vulkan 1.1 path equal to the byte; no new kind of validation message.
  Why: Cab603 issue #8, a Ryzen 5700G on Windows (driver 25.8.1), motion blur on: noise in blocks of 8x8 pixels in the lots' boxes. A trial of
  2026-12-28, one pass over the whole picture (`hud_whole`, gone), spread the noise over the whole picture. The reporter: clean with anti-aliasing off, and
  with blur off and the 3D at 67%. So the fault goes with copying the blurred picture (same size, mode 2) into the multisampled pass; **which part
  of that the driver gets wrong is not known**, and it was never reproduced here (HD 620, llvmpipe). Drawn apart, that copy is not made. Not yet tried on such a PC.
- **The layer above and the menus** last, at the output's size, one sample.
- With no polygon below the HUD (a screen of tiles) the layer below is drawn
  straight at the output's size. With some, it has the 3D's resolution.
- Bloom's levels keep the output's size, so the glow is as wide on the
  screen at every resolution. The HUD's 3D takes no glow when scaled.

#### Its cost

HD 620, 1920x1080 wide, defaults (4x MSAA, smooth, bloom), the GPU's ms, one
race frame each (a noisier laptop than 5h's: compare within the table):

| 3D | PE BEGINNER | BotE BEGINNER | of it "3D to full size" |
|---|---|---|---|
| 100% | 27.0 | 25.6 | 0 |
| 67% | 16.9 | 18.5 | 3.4, 4.5 |
| 50% | 13.1 | 14.3 | 4.5, 4.5 (before the last saving below) |

- The way back to full size costs about 3.5-4.5 ms here, so 85% gains little (24.6
  and 24.5 ms, measured with the first filter); 67% and 50% are the useful ones.
- About 1.9 ms of it is there without MSAA (PE, 67%: 12.2 ms in all against 20.2).
- BotE's leaves are drawn at the HUD's priority all over the screen: its box
  is the whole picture.
- A new layout (UNDEFINED) for the HUD's targets once a picture, not once a lot:
  0.9 ms less in PE.
- 150%: 55 and 52 ms. Not measured on the SER8 or a phone.

#### Checked

100% byte-equal to the build before: PE and BotE with and without MSAA and bloom,
both Vulkan paths, and four Get Bass pictures (its water too). 50, 125, 200%: the
two paths equal to the byte, the validation layer silent. A Scud capture drawn
with Daytona's ROMs is not the same from run to run (the old build neither): not
used.

### 5j. Ambient occlusion (2026-12-22; `video/ao.cpp`, `shaders/ao.frag`, `VkRenderer::draw`)

Settings > Ambient occlusion: Off (the default), Low, Medium, High (`ambient_occlusion`
in settings.ini, 0-3; `RenderSettings::ao`; `M3_AO=N`, debug). Off, nothing of it
exists and the picture is the old one to the byte. On a GPU that cannot read
multisampled targets of the player's sample count it stays off.

#### How it is drawn

- At "opaque done" (5h): the first priority's opaque polygons are drawn, nothing
  translucent yet. So glass, smoke, lane lines, painted shadows and decals that
  are translucent lie over it untouched; the HUD never gets any.
- Four passes of `ao.frag` over one triangle: the depth as distance (one sample);
  the occlusion; its noise averaged over 4x4 pixels (not over edges); multiplied
  onto the picture, multisampled as it is. Fragment shaders, so both Vulkan paths.
- The occlusion is horizon-based (Jimenez and others, 2016; our own GLSL): the
  highest thing to each side along a few lines through the pixel, and the light
  between. The normal comes from the depth.

  | Level | Size | Lines | Steps each way |
  |---|---|---|---|
  | Low | half | 2 | 3 |
  | Medium | half | 3 | 4 |
  | High | full | 2 | 4 |

- Radius 2.5 units (`AO_RADIUS`; tuned on Daytona 2, another game's world may have another
  scale), at most a tenth of the picture's height; power 2 (`AO_POWER`).
  Under 4 pixels of radius it fades out.
- **The mask**: the glow target gets a second channel while it is on (`glow_fmt`,
  R8 to R8G8): 1 for lit polygons, 0 for self-lit ones (flag 28 clear), less in
  fog by the polygon's own fog. So the glow target is drawn with bloom off too.
- One projection for the pass: the full-width viewport of the first priority
  with the most opaque polygons (Daytona 2's race viewports share one).

#### Faults met, and their cures

- **The whole road a few percent grey**, two causes. The steps are rounded to
  pixels, so a sample of the same plane stood a little over the horizon: what
  hardly rises over the surface's plane does not count. And each pixel's few
  lines were held to 1 before they were averaged: now divided by what the same
  lines give with nothing in the way, so open ground is exactly 1.
- **A halo round the cars' lettering** seen close: some decals are polygons a
  little off the body. An occluder counts from 0.02 units off the surface
  (`PROUD`), whole at 0.06; 0.04 lost the cars' own creases.
- **Low cost 8 ms**, most of it not the occlusion: a blend over every sample of
  every pixel, and 25 reads to average. Open pixels are now left out (`discard`) and
  the averaging is 8 gathers.

#### Its cost

HD 620, 1920x1080 wide, defaults (4x MSAA, smooth, bloom), the GPU's ms, the
"ambient occlusion" pass alone (`M3_LOG_GPU_TIME`):

| Level | PE BEGINNER | BotE BEGINNER | Scud MEDIUM pack | PE, 3D at 67% |
|---|---|---|---|---|
| Low | 6.2 | 6.6 | 6.8 | 2.6 |
| Medium | 8.1 | 9.4 | 9.4 | 3.5 |
| High | 18.0 | 19.9 | 19.7 | 7.1 |

The whole picture without it: 23.8, 27.9, 27.0 ms. Not measured on the SER8 or a phone.

#### Checked

Off byte-equal to the build before (PE and BotE, both Vulkan paths). On: the two
paths equal to the byte (4x MSAA; 67%; no MSAA and no bloom), the validation layer
silent but for the known unused glow output. Looked at: PE BEGINNER and EXPERT, BotE
BEGINNER and EXPERT, a Scud pack plain and mirrored, three of PE's views, the car
select (nothing is drawn there). `M3_AO_SHOW=1` draws the occlusion alone;
`M3_AO_RADIUS`, `M3_AO_POWER` try others. Known weak spot: fences (thin things
from the depth alone) shade themselves a little.

### 5k. Live shadows (2026-12-22; `video/shadow.cpp`, `shaders/shadow.vert`, `model.frag` `sun_shadow`)

A game may have some of its models (its cars) cast a shadow from the sun on the
lit polygons round them. In `SceneExtras::built` it fills `Scene::shadow`
(`SceneShadow`: level 1 or 2, the sun and the world -> view matrix, strength,
range) and marks the casters (`Scene::mark_caster`: `SceneInstance::caster`, vertex flag
7). No game asks: `SHADOW`, a constant of `model.frag`, is 0, a map of one texel
stands in the descriptor, and the picture is the old one to the byte.

#### How it is drawn

- **The map**: the casters' opaque polygons once more, depth only, before the 3D's
  pass (`draw_shadow_map`); 2048 texels wide at level 1, 4096 at 2. Polygons are
  taken as solid (no alpha test), glass casts nothing.
- **Read as each polygon is drawn** (not at "opaque done" as 5j): so edges are
  right under MSAA, translucent lane lines take the shadow with the road, and the 3D's
  pass is not broken. The light and the highlight are multiplied, before the fog.
- **Its place** (`fit_shadow`): round this picture's casters, at least 24 units
  wide, in steps of a quarter. Its axes are the world's and its texels stay on a grid from the
  world's origin, so that a still car's edge should not crawl as the camera moves.
- **The filter**: every texel within 3 (level 2: 4) weighed by a tent, by
  `textureGather`. No compare sampler, no noise. A caster more than 5-8 units above a
  place does not shade it (a bridge over this road).
- **A soft patch under each caster** (2026-12-22, `contact_shadow`; the maintainer: the cars still
  looked a little lifted). The sun's shadow is one grey all over, but a real car's is darkest
  where it nearly touches the road. A game lists where its casters stand (`SceneShadow::feet`: place,
  axes, half its size; the nearest 10 drawn) and how dark (`contact`): over the foot, gone
  0.35 units outside it and as the caster rises 1.2; whatever the sun. `scene_between` moves the feet as
  the casters. `M3_SHADOW_CONTACT=C` (0: none). Tried first and dropped: the map keeping the *lowest*
  surface, darker the nearer it is: car models have no floor, so a dark rim round a paler hollow.
- **Not shaded**: casters themselves, self-lit polygons (but level ones, below), faces turned from the sun,
  viewports that are not full width or are the HUD's. Less where the vertices'
  baked sun (`probe`) is low, to 0.4 of it.
- **A strength, not the sun's term**: with the ambient at 0.92 on Daytona's ovals
  the sun's term alone would make a shadow 8% dark, and 90% in a tunnel.
- Smooth motion: `scene_between` puts the matrix between the two pictures', as the models'.
- The level is kept when a scene asks for none (the pipelines are not made again);
  its viewports then have strength 0.

#### For a game that is not in metres (2026-12-23; Reel603's boat)

Every length above is in metres, `SceneShadow::unit` the game's units in one ("A game of another scale", below). What a boat needs
besides, the defaults a car's (merged with the scale 2026-12-23: Reel603's 41 frames the same as before; Cab603 and
Siren603 not run on the merge):
- `least`: the map's least width, metres.
- `bias`, with `mark_caster(in, true)`: a caster that takes shadows too, its own among them (a deck
  under its own seat); metres. 0.01 for the cars, which take none.
- `below`: only viewports of a lower priority take it (Reel603's 3D HUD is priority 2, with another frustum).
- `self_lit` false: no self-lit polygon takes it, feet or not (a lake). `Foot::soft`: the patch's edge and height, metres.
- They travel in free places of `model.frag`'s View (`spotd.zw`, `shsun.w`, each foot's first w); a foot is four vec4s, the
  fourth's x its `pale` ("A caster in the air", below: merged with `soft` 2026-12-23, both had used the first w). Reel603's
  regress and five frames with Live shadows the same; a game that sets `pale` has not been run on the merge.

#### Only where one can fall (2026-12-23)

`model.frag` with `SHADOW` compiled in is slower for every pixel, shadow or none (Reel603's lake, HD 620: +3 to 4 ms
at 1080p, the same with `SceneShadow::on` false or strength 0; the map itself next to nothing). So with a shadow
level the model pipelines have twins without it (`VkRenderer::plain`), and each draw takes the heavy one only if it needs it:
- `takes_shadow`: a triangle that is no caster, is lit (or `self_lit` with feet), is within `range` and touches a marked cell of
  the 64 x 64 grid. These are `sun_shadow`'s own ways out, so what is drawn does not change.
- Opaque polygons model by model in the buffer's order (`model_runs`; neighbours of one kind in one draw); a viewport's
  translucent ones all together. Depth-only pipelines never have it.
- `M3_SHADOW_ALL=1`: the heavy one wherever the viewport is shaded, as before (to compare; the look at the triangles is still paid).

#### Its cost

HD 620, 1920x1080 wide, defaults (4x MSAA, smooth, bloom), the GPU's whole ms:

| Level | PE BEGINNER | BotE BEGINNER |
|---|---|---|
| none | 25.4 | 30.4 |
| 1 | 27.3 | 31.1 |
| 2 | 26.8 | 31.7 |

- One run each, so 1 and 2 differ by less than the noise. The map itself is
  0.2 ms at level 1, 0.7 at 2; the CPU's part grows by 0.4-0.6 ms.
- **The filter over empty road was nearly all of the first version's cost** (7 ms at level
  1, 15 at 2, in PE). `fit_shadow` marks a 64 x 64 grid of where casters
  are (each triangle's box, wider by the filter's reach), and the shader looks there
  first: the same picture to the byte in three frames.
- The patch under each caster: +3 ms with every road pixel asking every foot, 0.5-0.8 ms with the feet
  in the same grid (PE; frame 3980 the same to the byte; in 4040 the feet
  take the map one size step up, so the shadows' edges change by up to 8 of 255).

#### Checked

Off byte-equal to the build before (PE and BotE frames). On: both Vulkan paths equal
to the byte (three frames), the validation layer silent but for the known unused glow
output. On the SER8 0.3-0.6 ms of GPU time (Cab603's TECHNICAL 5d); not measured on a phone; the edges' steadiness in motion not judged
by eye in the window.
`M3_PRINT_SHADOW_MAP=1` prints the map's fit; `M3_SHADOW_STRENGTH=S` tries a strength.

#### Self-lit roads take shadows too (2026-12-22)

Report: no live shadows on Scud's BEGINNER NIGHT. Its road is drawn self-lit (flags bit 28 off, a light of 2.198, normals as
any road's), and `sun_shadow` left out all that is self-lit, meant for lamps and signs. Now a self-lit polygon takes one when it is
solid and level with the casters' feet (within 45 degrees). Found with `M3_PICK`; seen in a race there.

#### Paint on the road takes them (2026-12-22)

Report: Daytona's START / FINISH line stays bright under the AI cars. The line is self-lit *and* see-through (`M3_PICK`: flags
02007071), which the rule above left out for the sake of smoke and spray. Those are cards that face the eye, so a see-through self-lit
polygon now takes a shadow when its surface itself (from the derivatives of its place, not its normals, which a card may have any way)
is level with the casters' feet. Seen with a car standing on the line, before and after; smoke was not looked at on purpose.

#### A caster in the air (2026-12-23)

`SceneShadow::Foot::pale`, 0-1: how much of the sun's shadow this caster does not leave, for a car the game knows to be high over
the road. `contact_shadow`, which goes over the feet anyway, looks from the pixel towards the sun: if that passes within 1.5 m of
such a foot and over 0.3 m above the pixel, the shadow there is that much paler. At 0 (any game that does not set it) nothing is
worked out and the pictures are the same to the byte. The feet are the nearest ten, so a game lists those in the air first.

#### The sides the eye does not see (2026-12-23)

Report (Siren603's README picture): a part of the ambulance's live shadow missing. The walk leaves out opaque polygons turned away from the
eye, as the Real3D does, so a caster was only its visible side: seen from low behind, no roof, and a bite out of the shadow where
the roof's should be. `SceneExtras::keep_hidden` (off unless a game says) keeps their places in `Scene::hidden`, a range a model
(`SceneInstance::first_hidden`); the map draws a caster's after its visible ones, never the picture, and `scene_between` moves them alike.
A model with only such polygons now has an instance. Found by drawing a saved frame with `M3_NO_CULL=1`: 2571 vertices in the map, 5217
 with them. Off, the pictures are the same to the byte. Cab603 asks for it at Live, Reel603 does not. Looked at
 (2026-12-23, both built on ab80b2e, the hook off and on in one binary, live shadows, 960x720): **Cab603 has the fault, small**: its map
 lacks 23-43% of the casters' vertices; of 11 pictures (PE's garage 330-500, a race to 4200) five change, all only darker, 5 to 2408 pixels:
 the ground right of the player's car at 3900, the garage's floor by the crew. **Reel603 does not need it**: its map lacks half, but
 of eight pictures (the attract's boat, LODGE's deck 5394-5470) one changes, by 3 pixels. `M3_NO_CULL=1` cannot answer this: it draws those sides in
 the picture too (Get Bass's lake loses its reflections).

#### A game of another scale (2026-12-23)

The lengths above are metres: a unit is one in Daytona's and Scud's worlds, but 0.1 m in Emergency Call
Ambulance's, whose shadows came out with a tenth of the soft edge and lost any caster over half a metre up.
`SceneShadow::unit` (units in a metre, 1 unless the game says) scales them: the map's least width, the
feet's soft edge, the bias, the height a caster counts to, how far a foot is looked for between two pictures. `range` and
the feet stay in the game's units. With 1 the pictures are the same to the byte.

### 5l. Two frames in work (2026-12-22; `VkRenderer::Frame`, `wait_ready`)

#### What was slow

`present` waited for draw's fence before it recorded its blit, and the next `draw`
waited for the blit: the CPU's part of a picture and the GPU's added up. Now the CPU
makes a picture while the GPU draws the one before.

#### What there are two of

- `Frame`: both command buffers and fences (draw's, the blit's), the acquire semaphore, the
  buffers the CPU writes (staging, vertices, UI vertices, point lights, `ViewData`, the
  water's) and the two descriptor sets that name them, its range of the timestamp queries.
  `cmd` is the current frame's draw buffer. **A new buffer the CPU writes each picture goes in `Frame`.**
- One of each stays: targets, sheets, layer images, atlas, title picture, the UI's sets. The
  GPU writes them, in order: one full memory barrier at the start of draw's commands puts
  all of the frame before ahead of this one. The barriers after it order only the frame itself.
- Before one of those is freed, or a set rewritten that both frames' sets share: `wait_all`.
  A set write for a shared image goes to both frames' sets.
- Two submits a picture still: in one, the wait for the screen's image would hold up the uploads too.
- `wait_ready` (the window's loop calls it before it takes the newest frame and the
  smoothing's moment): the wait is over before what is shown is chosen. `draw` waits itself if not called.
- `M3_FRAMES_IN_WORK=1`: the old way, for comparing in one build.

#### Numbers

HD 620 laptop, a window of 960x540, 4x MSAA, bloom, smooth motion, Cab603's PE race; 5 s means in the race:

| | Pictures a second | GPU ms | Begun to done, ms |
|---|---|---|---|
| The build before | 41-44 | 6.9-9.6 | not measured |
| One in work | 41-45 | 6.8-9.9 | 22-25 |
| Two | 55-68 | 6.3-9.3 | 24-30 |
| Ambient occlusion Medium, one | 37-39 | 7.7-11.6 | 26-27 |
| The same, two | 48-55 | 7.5-11.7 | 28-30 |

- **The delay**: "begun to done" (`M3_LOG_GPU_TIME`) runs from `wait_ready` to the end on the GPU, and only of
  pictures the CPU had to wait for (with two, 4-57 in 5 s: a small sample, the slowest ones). So a few ms
  more, not a whole picture. Where the screen paces the loop (the menus here) the wait is in the acquire, as before.
- With two, the CPU's own part (the tile layers, ~7.5 ms here) is what is left of the limit on this laptop.

#### Checked

- Pictures against the build before, four draws overlapping, 640x360 wide, 16 cases (four frames: plain, ambient
  occlusion, 1.1 path with 3D at 125%, live shadows) and three of Scud's MEDIUM: the same, but for up to ~7 pixels
  in some, which **the build before differs by from itself** too (seen on PE frame 4200 and a BotE frame; not looked into).
- The validation layer with its synchronization checks (`VK_LAYER_VALIDATE_SYNC=1`): silent but for the known
  unused glow output, headless and in the window (F9, F11, pictures taken, and the filter, lighting, MSAA, output
  size, 3D resolution and shadows changed in play). Without the barrier it reports
  write-after-write hazards, so it does look across frames.
- Not checked: the water pass with two frames (no game here uses it), a phone, a lost surface.

### 5m. HDR output (2026-12-22; `video/hdr.cpp`, `shaders/hdr.frag`, Settings > HDR)

#### What it is

Lamps, flames, bright skies and the sun's glints brighter than the HUD's white, on a screen that takes HDR10.
Off by default; off, nothing changed (formats, pictures).

- `hdr_on`: the picture's targets are 16-bit floats (`color_fmt()`, all that were `COLOR_FMT`), so what goes past 1 is kept.
- `sc_hdr`: the swapchain is 10-bit `HDR10_ST2084` (`VK_EXT_swapchain_colorspace`, asked for with a window), and `present`
  draws `hdr.frag` in place of the blit: gamma 2.2 to linear, 1.0 = `hdr_white` nits (200), from there a soft
  shoulder to 1000 nits (twice the white from 500 up, `hdr_peak`) by the strongest colour (the hue kept), BT.2020's primaries, the PQ curve. `VK_EXT_hdr_metadata`
  is sent where there is one. `hdr10_code` is the same sum on the CPU.
- `present` compares `sc_hdr` with what is asked and makes the swapchain again; a plain picture made on the way (the
  title's, `rs.hdr = false`) does not.

#### What goes past white

- Self-lit polygons, by bloom's own glow measure (`model.frag` `g`): times 1 + 0.35 g (`M3_HDR_BOOST`), before the fog.
- Highlights, uncapped light and bloom's sum: what 8 bits cut off at 1 is simply kept. Nothing over 2.5 (`opt.w`).
- The HUD's 3D (priority 3 and up) stops at 1 and is not raised (the dial and the map's arrow shone at first); the tile layers
  and the menus stop at 1 too. Bloom's prefilter reads the picture held to 1: the glow as without HDR.
- **White paint on a road is self-lit in these games**, no different from a lamp to us: at 0.6 the dome's chequered
  line glared, so 0.35. Past white in five frames (PE twice, Scud's night and MEDIUM, the dome's line): 5-10%, the dome's 21%.
- Alpha is held to 1 in the shader: a float target does not, and blending needs it.

#### Who offers it

A surface that lists HDR10 does not mean an HDR screen: this laptop's Wayland desktop lists it on a plain one and turns the
picture back. `Window::screen_hdr` asks SDL on Wayland and Windows; on X11 (gamescope) SDL knows nothing, so the surface's word is taken.

#### Checked

- HDR off against the build before, 992x768, three set-ups (plain, 1.1 path, 3D at 67% with ambient occlusion): PE twice and one more
  byte-equal. Two Scud frames drawn with PE's data differ from run to run, in both builds, among the same few pictures.
- `M3_HDR=1 M3_HDR_BOOST=0` against 8 bits: a level or two (blending rounds no more), more only on highlights under glass.
- `M3_HDR_CHECK=1`: the pass into a 10-bit image against `hdr10_code`: 1 code of 1023 apart at most, both Vulkan paths.
- The validation layer with synchronization checks: only the known unused glow output. The HDR10 swapchain itself run in the window
  here (`M3_HDR=1`, `hdr = 1`), on a plain screen: **not seen on an HDR screen yet**.
- Cost on the HD 620 at 1080p, 4x MSAA, bloom: 27.5 to 30.1 ms (opaque +1.1, bloom +1.2), without the last pass. SER8 not timed.
- Known limit: an anti-aliased edge against something far past white looks harder (the average is taken before the curve).

### 5n. SMAA instead of multisampling: looked at, not built (2026-12-22)

The question: a filter over the finished picture (SMAA: find the edges, weigh them,
blend; three passes) in place of 4x MSAA. HD 620, 1920x1080 wide, smooth, bloom, no
ambient occlusion or live shadows, frame 4200 of three Cab603 races, the GPU's ms, two passes:

| MSAA | PE BEGINNER | BotE BEGINNER | Scud MEDIUM's pack |
|---|---|---|---|
| off | 21.0, 20.9 | 20.1, 20.2 | 13.5, 13.1 |
| 2x | 26.3, 26.3 | 24.8, 24.9 | 17.2, 17.0 |
| 4x | 28.2, 28.4 | 27.2, 27.2 | 18.5, 18.3 |

- 4x costs 5-7.5 ms here, most of it already at 2x (3.7-5.4): the most SMAA could save, before its own cost.
- One full-screen pass over the 3D costs 1.8-2.1 ms (5i's, `M3_SCALE_3D=99`, no MSAA). SMAA has three,
  its last two mostly at edges: 3-5 ms is a **guess**, so a gain of 1-4 ms of 28.
- On the SER8 (Radeon 780M, 1080p) 4x costs about 0.8 ms of 5.9: next to nothing to gain.
- What it would lose, from pictures without MSAA beside 4x: fence posts, thin roof bars and
  lines, far cars a few pixels wide are broken or missing in the one sample a filter would
  get; 4x has them whole, and alpha to coverage smooths the fences. A filter cannot bring back what
  was not drawn, and such things flicker as the car moves (reasoned, not measured).
- **So no**: MSAA stays. A slow GPU gains far more from 3D resolution (5i: 67% takes 26 ms to 17-18), or MSAA off.
- Not tried: SMAA's own picture and time; phones, where MSAA with bloom is dear (17) and the app starts with it off.

### 5o. Settings' Quality, and Back to the title (2026-12-22; `ui/settings.*`, `ui/frontend.*`)

- **Quality**, the first row of Settings' Display: Lowest, Low, Medium, High, Highest
  (`Settings::QUALITIES`), each setting every row that costs the graphics card:

  | | Lighting | Textures | MSAA | Resolution | Bloom | AO |
  |---|---|---|---|---|---|---|
  | Lowest | Arcade | Arcade | off | 540p | off | Off |
  | Low | Enhanced | Arcade | off | 720p | off | Off |
  | Medium | Enhanced | Smooth | 4x | Full | off | Off |
  | High | Enhanced | Smooth | 4x | Full | off | Medium |
  | Highest | Enhanced | Sharp | 8x | Full | off | High |

  **3D resolution is in no level** (the maintainer, 2026-12-22): a level leaves it as it is, and it never makes a Custom. **Medium is the PC's default**, Low the phone's (`Settings()`).
  A game adds its own rows through `GameRows::set_quality` / `quality_is`.
- Left alone, as matters of taste or of the screen: Fullscreen, Widescreen, Picture width, Smooth motion,
  HDR and its white, the frame rate, the menu colour.
- **Custom** is shown when the rows fit no level. The level is not saved but read back from the rows, so
  an older `settings.ini` keeps all it had. Stepping off Custom keeps it for the run
  (`FrontEnd::custom`, `keep_quality`): it is one more step after Highest.
- **Chosen, not measured, as whole levels**: from the costs in 5d-5n; High is near what a 780M held at 60
  pictures a second (Cab603's TECHNICAL 5d); Highest was expected not to hold 60 there, but
  the maintainer finds it fine on the 780M PC (2026-12-22).
- **Bloom is off at every level** (the maintainer, 2026-12-22): turned on by hand, Quality reads Custom.
  A game may ask for it (`GameModule::bloom_by_default`, `Settings::game_bloom`; Get Bass,
  2026-12-23): then on by default and in Medium, High and Highest; a saved setting is kept.
- **The same levels on a phone** (the maintainer, 2026-12-22: a name means the same everywhere). A Pixel 3
  (Adreno 630, Turnip, 2160x1080), the frame counter in one PE race: Lowest 54, Low 57, Medium 28, High 5, Highest 3 (the last two with bloom, off there since);
  an old phone, and it starts at Low.
- **Back on the main menu** goes to the title (the logo and the picture move back, the music goes on);
  Back on the title asks "Quit?" (`ask_quit`, on Cancel at first).
  Fault met: on the way back the main menu's panel was still drawn, with `stack[0]` of an empty stack: a crash unless a page had
  been opened before (the vector's old memory). `draw_arcade_menu` is for MAIN only there; a menu test should go title, menu, Back with nothing between. Quit in the menus quits at once, as before.
- **A list that must not scroll** (PREPARE, the first start's ROMs) and is still too long with its rows
  closed up: every label at the hints' size (`dense` in `draw_game_rows`). Cab603's PREPARE with nine jobs lost
  its first rows before.
- **The keys' line** names what is there: on a phone without a pad "TAP TO SELECT   PHONE'S BACK: GO BACK"
  (was the keyboard's; seen on the Pixel 3); on the first start's ROMs no Back, which does nothing there.
- **Reset to defaults** (2026-12-30, the maintainer's wish), the last row of Settings: a pop-up asks (on Cancel, as Quit?), then `Settings::reset` gives the
  page's rows the values of a new player (the first-start sound levels and a game's bloom with them) and `GameRows::reset_settings` the game's own. Kept: the Controls page (its
  own reset is there), the graphics driver, the game played, and whatever the game keeps off this page. It may switch to fullscreen, the default. A test: "settings".

### 5p. The CRT look (2026-12-23; `video/crt.cpp`, `shaders/crt.frag`, Settings > CRT look)

Off (the default), Scanlines, Colour stripes, Trinitron or JVC; under it Scanline count, Scanline gaps and Curved screen
(shown with a look on). One pass over the finished picture, menus included, in `present()`: in place of the blit, or of
HDR's own pass (`hdr10.glsl` is their common last step). Our own sums; in no Quality level. `crt_look()` makes the numbers.

- **In Settings** (2026-12-23) the rows have their own section, CRT screen; what was one long Display list is now Graphics
  (Quality first), Light and shadow (the game's own rows in it), Display (the screen, HDR, the GPU driver last) and CRT screen.
- **Scanlines**: a cosine about 1 down each line, in linear light, so the mean brightness stays; shallower where the
  picture is bright (0.75 to 0.35), as a strong beam is wider. The wave's mean over the pixel's height is taken, not its
  value at a point: no moire seen at 1080p, where a line has 2.8 pixels. Held to white without HDR (the hue kept).
- **Gaps** (Thin, Normal, Thick: the depth times 0.55, 1, 1.5): past 0.75 a second cosine at twice the pitch narrows the
  line, to all but black between at 4/3; the mean stays 1.
- **Lines**: Auto is a line a row for a picture of 384 lines or fewer, else the look's own (384, the arcade's; 240 on the
  two televisions). Or 240, 288, 384, 480. A line needs 2.5 pixels; with fewer, one every 3 pixels (`crt_lines`), or they would beat.
- **Low pictures** (Resolution 384p and 240p, `render_height`): with a line a row (`rows`), each line takes its own row's
  colours, blended only close to the next: crisp down, soft across, as a tube. At 240 the 2D layers are averaged over
  the pixel (`layer.frag` `reduced`, only where a picture is over a tenth smaller): one sample a pixel dropped rows out of the letters.
- **Masks**: stripes, red, green, blue, each a pixel wide (two at 4K), their mean 1; slots, the same with a bar across each
  triad every sixth row, every other triad's half way.
- **Trinitron and JVC** are after the kinds of tube, not measured from a set. Trinitron: a fine beam, deep stripes, a
  cylinder of glass (top and bottom bow, the sides upright). JVC: a softer beam, slots, both ways curved.
- **Curve** (Slight, Full): x grows with y squared and y with x squared, most at the edges; round corners, black past them.
- **HDR**: HDR white goes to 800 nits; the peak is 1000, from 500 up twice the white (`hdr_peak`), so the lines keep room above it.
- **The swapchain**: made again with images that can be drawn into when the look goes on; where the surface has none,
  the blit stays (`sc_crt_no`). Off again: the blit, on the same swapchain.
- Pictures the window saves are without it. `M3_CRT=0..4`, `M3_CRT_LINES`, `M3_CRT_GAPS`, `M3_CRT_CURVE` are over the
  settings, and show it in headless pictures; `M3_CRT_SCREEN=3840x2160` with a small `--gpu` is a low picture on that screen.

Checked (first two looks): off, a race frame byte-equal with the build before; HD 620 at 1080p, the last step on the GPU:
0.9 ms the blit, 1.5 Scanlines, 2.0 Colour stripes (one reading, the laptop busy). Scanlines and stripes approved on the SER8 on a TV.
Checked (the rest): Scanlines and stripes within 1 of 255 of before, on under 0.2% of the pixels; off and 496x384 byte-equal;
all looks at 4K from 384, 240 and 2160 lines, and 1080p; the rows in the window; HDR10's swapchain at 384p with a
Trinitron under the validation layer: nothing new. Mean linear light of that frame at 4K: 0.317 off, 0.298 Scanlines, 0.26-0.28 the
televisions (what white cuts off without HDR). HD 620, a 1920x1080 window, curve Slight, 4x MSAA (one reading each):
the last step 0.7 ms the blit, 2.9 Trinitron, 2.7 JVC at 384p; the picture itself 46 ms at full size, 9.7 at 384p.
Checked (the Windows build under Wine, HD 620): one race frame, off and all four looks at 1080p, all four at 384p and the televisions
at 240p on a 1080p screen: byte-equal with Linux's; the window at 384p with each look, slightly curved, captured from the screen: the look is there.
Not checked: a real HDR screen, a phone, real Windows and its drivers. Not built: the menus kept clean.

### 5q. Pictures into a pipe (2026-12-23; `tools/picture_pipe.h`, the headless program's `--pipe`)

- `--pipe FROM-UNTIL[,FROM-UNTIL..] "COMMAND"`: the pictures of those frames
  (what `--shot` would write) go raw, R G B A from the top row, to a command's
  input; one run of the command a range, `{size}` `{rate}` `{from}` `{until}`
  filled in. The rate is the board's, 125000/2173 (57.52). A minute of 4K as
  PNGs is some 80 GB; into x264 it is about 2 GB (crf 12).
- A command that ends early or with an error stops the run, which returns 1
  (or ends by SIGPIPE). Checked: two frames equal their PNGs, byte for byte.

### 5r. A video from a clip list (2026-12-23; `tools/video/make_video.py`)

From a game's folder: `core/tools/video/make_video.py LIST.toml list | look |
make | join` (its head says what each does). The runs repeat exactly, so takes
are chosen small (`look`: a contact sheet; `make --size 640x360`) and only the
chosen ranges drawn at full size. A clip is made again when anything it comes
from changes, or with `--again` (a new build of the program is not seen).
The list (TOML; an unknown word is an error):
- `[video]`: `size`, `crf` (12), `preset`, `out` (a folder never committed),
  `font` (the set's `font.png`), `font_cell`, `colour`, `title_colour`, `text_colour`, `sound_fade`, `loudness` (the whole brought to it, -14 LUFS).
- `[look.NAME]`: `env` and `args`, how pictures are drawn. `[take.NAME]`: one run:
  `press`, `args`, `env`, `set`, `look`, or `like` another take with changes; `size` and
  `scale` when it is drawn at another size and fitted in (`neighbor` for the arcade's 496x384);
  `game` (another project's folder), `program`, `eeprom` for a run of a sister project; `volume` for all its clips.
- `[music.NAME]`: `track` (the music board alone, `--dsb-track`) or `file`; `seconds`, `start`, `volume`.
- `[[clip]]`, in order: `name` and one of `take` + `from` + `until`; `card` (lines in the
  game's font, `picture` above) + `seconds`; `file` (a recording or a still) + `start` + `seconds`. Also `text` (a
  caption; `text_at`: "bottom" unless given, "above" what a game writes in the bottom left corner, "top", `text_seconds`), `against` (another take of the same frames, wiped to this one),
  `crop` (left, top, size, 0 to 1: that part fills the frame), `fade`, `volume`,
  `music` (a name: from here until another, or `none`).
Sound: each run's `--wav`, cut by the frame count, so it never drifts from the pictures.
A card between two takes has their sound under it: the one before goes on under its first two thirds,
fading out (an L cut), the one after comes in under its last two thirds (a J cut); each clip's sound is
kept with 5 s before and after it for that (`HANDLE`).
**ffmpeg 9.1's AAC encoder can hang** (its default search, 384k at 48 kHz, on our sound: it spun
until killed, and ignored SIGTERM); `-aac_coder fast` ends. The join has a time limit too.
- The last tune goes down with the last clip's own fade when that is longer than
  1.5 s (2026-12-24): a closing card with `fade = [0.8, 3.2]` ends picture and
  music together.

### 5s. Reflections in the cars' paint and glass (2026-12-25; `video/reflect.cpp`, `shaders/reflect.glsl`, `shaders/paint.glsl`)

Off unless a game asks (`Scene::reflections`, set in `SceneExtras::built`) and marks its cars there (`Scene::mark_reflects`: bit 22 of `tex0`,
for `flags` is full). No ray tracing, on any GPU: ray queries were tried too and stay on the branch `ray-reflections`.

- **What**: the world's opaque polygons are drawn once more into a 320 x 180 picture without the cars; each pixel of a marked
  model that asks for a highlight (flag 15) looks up the way its mirrored view goes. A clear coat is added over the paint
  (0.26 straight on, about six times a real coat's, or it is not seen from the chase camera; at most 0.60 at a grazing angle).
- **Bright things gleam, an even road does not** (2027-01-02; opaque paint only, glass as before): the coat is weighed by the cube of the
  mirrored brightness (twice y^3; before, y times 0.5 + 1.5 y), half of it in the paint's own hue, and the paint is dimmed only as far as there is a
  reflection. Before, a pale haze: `M3_REFLECT_SHOW=1` shows nearly all of a car mirroring two flat tones, road grey and plain sky, and that grey (luma about
  0.6) was added everywhere. Colour (max - min of R, G, B, mean over the cars' pixels) in four saved PE frames, off / before / now: 0.457 / 0.350 / 0.429,
  0.280 / 0.233 / 0.270, 0.332 / 0.270 / 0.323, 0.434 / 0.312 / 0.412. The price: from straight behind it is hard to see. At night only lamps are mirrored (by the formula; not looked at).
- **As if all of it were far off**: a place in the picture is a direction only. No car is seen in another, nor a car's own parts.
  A view that goes behind the eye is looked up ahead; past the sides the look-up widens (else stripes); over the picture's top edge a
  plain blue sky takes over (else the wall at the edge covers a roof seen from above). **Indoors that sky is wrong**: a hall's roof
  or a tunnel's is not seen in the paint, which goes a little pale and blue there. Fences and smoke are not in the reflection.
- **The sky is the game's to say** (2026-12-26): `Scene::reflect_sky`, level with the eye and straight up, a clear day's unless set in
  `SceneExtras::built`. Siren603's nights showed the need: a black car's glass went pale blue. It gives its fog's colour, which is its sky's haze in every case.
- **A car's cabin, driver and wheels** may not be marked and hung in the paint as a black blot: a model wholly within a
  marked one's reach (its ball, 1.2 times the squared radius) is left out of the small picture too.
- **Apart from live shadows** (5k): either alone or both; with reflections alone nothing is set down or cast.
- **Its own shader build** (`-DAROUND`): with `model.frag` the pass had the picture it draws into bound as a texture
  (VUID-vkCmdDraw-imageLayout-00344).
- **Made when first asked for** (`reflect_made`: the picture, the pipelines with `REFLECT`), then kept, as the shadows' level. Never asked: a texel for the descriptor.
- **The Vulkan 1.1 path** names formats by view: a new target goes into `view_format` too (the validation layer found it missing;
  the picture was right all the same on the HD 620).
- `M3_REFLECT_SHOW=1` the reflection alone, `M3_REFLECT_AMOUNT=A` its strength (1). `M3_LOG_GPU_TIME` prints the run's mean at the end of a headless run.

- **Only the cars pay for the shader**: `model.frag` with `REFLECT` compiled in is slower for every pixel, reflecting or not (as with the
  shadows, 5k; the Pixel 3's whole 3D +16 ms, the HD 620 hardly at all). So the pipelines have a third set with it (`VkRenderer::coat`),
  taken by marked models alone (`model_runs`, with the shadows' choice) and by the translucent polygons of a viewport that has marked ones.
- **What lies in a car's reach** is looked for by depth (the marked parts sorted): every model against every part was 3 ms of the CPU here, 11 on the phone.

**Cost**, one saved frame of PE BEGINNER (4000), off and on, two runs each, within 0.5 ms of each other:

| | the GPU's whole ms, off | on | the CPU's part, off | on |
|---|---|---|---|---|
| HD 620, 1920x1080, 4x MSAA | 25.7 | 26.5 | 3.3 | 4.4 |
| Pixel 3 (Adreno 630, its own driver, Vulkan 1.1), 1280x720, 2x MSAA | 24.9 | 31.1 | 9.4 | 12.5 |

The pictures stayed byte-equal through both changes. Not measured: the SER8.

### 5t. Motion blur (2026-12-26; Settings > Motion blur; `video/mblur.cpp`, `shaders/mblur.frag`, `Scene::motion`)

Off by default, in no Quality level (`motion_blur` in settings.ini; headless `--motion-blur N`; `M3_MBLUR=N` over either): Low (1) half a board picture's
motion, High (2) a whole one. A program asks `VkRenderer::motion_blur()` and then gives `scene_between` its `motion`.

- **Where things were**: `scene_between(..., motion = true)` already pairs each model with itself in the picture before; it now also
  gives the camera's motion (still scenery's) and a list of what moves otherwise (`SceneMotion::movers`: the cars, the player's too). No motion after a camera cut.
- **The passes**, after the 3D and before bloom: 0 each pixel's way on the screen from the depth and the camera's motion, at half
  the size; 1 the movers' polygons over it, where nothing is nearer; 2, 3 the longest way by tile, then of the 9 tiles round;
  4 the picture gathered along it (the published way of McGuire and others, 2012: what is in front smears over what is behind, not the other way about).
  A smear is a 15th of the picture's height at most. Where the tiles round all move much alike, a plain mean does (a third off the cost).
- **The HUD stays sharp**: with the blur on the 3D always has a picture of its own (`scaled()`), so the HUD's 3D is drawn after, as in 5i.
  At the same size `scale.frag` copies pixel for pixel (mode 2).
- **A car's windows** write no depth and smeared as the road seen through them: a mover's translucent polygons are uploaded once more
  as one run and drawn in pass 1 too, only for models that have solid parts (not smoke, not flat shadows).
- **A car keeping up with the eye stays sharp**: its bounce is a few pixels a picture, so a mover's blur comes in only from a fraction of the longest smear.
- **The car the eye follows is always sharp** (2026-12-30): a wall hit or a spin jolts it past that fraction, and it smeared. A game marks its
  instances `SceneInstance::followed` in its scene hooks while `Scene::blurred` says the blur is on (the shells set it before the walk); such an instance is
  a mover that stands still on the screen. Rivals and scenery smear as before.
- **Sparks stand still on the screen** (2027-01-01; Cab603's issue #14: a scrape's long streaks vanished, smeared as the wall behind them). They are see-through only, so
  they leave no depth, and each picture's are new things (none pairs with the picture before; alone in a viewport, it counts as cut), so their motion is not known. But
  they are drawn as streaks: their smear is in the picture already. `scene_between` lists them (`SceneMotion::streaks`): an unpaired model of one to four see-through
  textured polygons of its own light, at least half of them over 1.5 times as long as wide. Measured on PE's attract: smoke's are square, fences always pair;
  the flags of all three are the same, so they cannot tell. Pass 5 (after 1) draws them with no way, only where their texture's alpha shows (a quarter), so the wall round them
  still smears. Sparks faded to a square stub still smear. `M3_PRINT_SMOOTH=1` counts the streaks.
- **The world's priority** (2027-01-02): the camera's motion was looked for in priority 0 only, the racing games' world. Emergency Call Ambulance draws its streets
  at priority 1 (nothing at 0), so no motion was ever known and the blur did nothing there (5 pixels of a picture differed). Now the first priority that has models is the world.
- **A window drawn after the world** (the same game's patient, priority 2) began with the whole screen's depth cleared, as the board does: the streets then read as
  the sky, and only a turn smeared them. With the blur on, a later priority clears its own viewports' rectangles alone (nothing is drawn or tested outside them: the same picture).
  In pass 0 such a window, narrower than the screen, is set still and in front, so the street does not smear over it; what moves in it still does.
  `M3_PRINT_SMOOTH=1` prints each viewport's priority, pairs and whether its motion was found.
- **A wheel's turning** is not blurred (how far it turned in a frame is not known): it goes with its car.
- Switches: `M3_MBLUR_SHUTTER=F` the part of a picture's time, `M3_MBLUR_SHOW=1` the ways as colours (grey: still).

**Cost**, PE BEGINNER frame 3900, HD 620, 1920x1080, 4x MSAA: 8.6 ms at 1, 11.3 ms at 2, and 1.4 ms more for the copy; the CPU's part +0.5 ms.
Checked: PE, Battle on the Edge, a Scud pack; smooth motion on in the window; the Vulkan 1.1 path (the same to the byte); the validation layer (nothing from these
passes); the dome, a mirrored race, with bloom, High ambient occlusion and the 3D at 67%, the CRT look; HDR's 16-bit picture; off, regress passes; the Windows and
Android headless builds compile. Not checked: the SER8, a phone, an HDR screen, Windows running.
Known: smoke and other see-through things take the motion of what is behind them.

### 5u. The wet road (2026-12-26; `Scene::wet`, `Scene::mark_wet`; `video/wet.cpp`, `shaders/wet.frag`)

Off unless a game asks: in `SceneExtras::built` it sets `Scene::wet` (on, its world matrix with y up), marks its cars `SceneInstance::dry`
and calls `mark_wet`. Off, the pictures are byte-equal with the build before.

- **What is ground**: by polygon, on the CPU (`mark_wet`): within 45 degrees of level (ovals bank 30 and more), of a world's viewport, and seen from
  its upper side. "Below the eye" was tried first and left the top of a bank dry with a hard edge. Marked by bit 23 of `tex0` (`WET_GROUND`).
  By colour, in `model.frag`: grey or blue is road (Scud's night road is teal); green or warm is grass, concrete, sand, and stays dry. The share goes into
  the glow target's b (the target is RGBA8 once a wet road was asked for), less in fog.
- **The passes**, at "opaque done" (5h), under everything translucent: 0 the depth as distance, half the size, one sample; 1 each ground pixel's mirrored
  view followed over the screen, 20 steps and 5 halvings, into what is drawn there; past the picture's edge a sky colour (`SceneWet::level`, `up`); 2 the
  4x4 noise averaged, drawn out up and down; 3 laid on, the ground darkened. Ripples and puddles are noise fixed in the world.
- **What it cannot show**: what is not in the picture (behind the eye, under a car), and anything translucent (fences' mesh, smoke). Paint laid on
  the road as a translucent polygon (PE's start line) mirrors nothing.
- **Stronger than water**: 8% straight down, towards 85% at a grazing angle; true water's is not seen from the chase camera. The mirrored colours are 30% paler (the skies are very blue).
- Made with the first scene that asks (`depth_reader`), then kept. The glow mask is averaged only where it is read, but on the Vulkan 1.1 path: its
  passes average all targets or none, and a missing one crashed there.
- Switches: `M3_WET_SHOW=1` the reflection alone, `2` the ground; `M3_WET_AMOUNT=A` its strength (1).

**Cost**, PE BEGINNER, one frame, HD 620, 1920x1080, 4x MSAA: the GPU 22.0 ms without, 33.1 with (the passes 7.3, the mask and the extra averaging the rest); the CPU's part +1.3 ms.
The first version took 41.9: it followed the rays through the multisampled depth and worked the puddles out at full size.
Checked: with ambient occlusion, motion blur, reflections, live shadows and smooth motion at once; 1 and 4 samples; the Vulkan 1.1 path; bloom; the validation layer with its
synchronisation checks (nothing new). Not checked: the SER8, a phone, Windows running, HDR.

### 5v. Headlights: a point light with a way (2026-12-26; `spot_way`, `model.frag` `point_lights`)

- A point light (`SceneExtras::lights`, 8 floats) whose last float is not 0 is a headlight: its way ahead in view space, folded on an octahedron,
  12 bits a side (`spot_way`, `spot_unpack`). Full within 11 degrees, gone at 35, falling evenly to its radius; a surface seen edge-on still takes a third (roads).
- **In the light, before the texture**: a pass of its own at "opaque done" was made first and thrown away. It could only multiply what was drawn, so a
  floor drawn nearly black stayed black while what was light already went white where several beams met.
- A polygon wholly outside the cone does not get the light's bit (scene.cpp): the same picture to the byte, 5.6 ms in place of 10.2 (below).
- Self-lit polygons take none, as with every point light: Scud's night road is painted at its full light, so lamps cannot show on it.

**Cost**: only polygons in reach pay. A Scud MEDIUM frame in the dark hall (3480), HD 620, 1920x1080, 4x MSAA, five cars' lamps besides the torches: the GPU 36.5 to 42.1 ms.

**The dearest place, by setting** (2026-12-30; the maintainer's SER8 fell to about 50 a second there with everything at its highest). The same frame, HD 620, 1920x1080 wide,
reflections and live shadows High; the GPU's ms, single runs that differ by up to 10 ms in the opaque pass from heat (without the wet road measured 109.1, over the 105.4 with it):

| | whole | opaque | ambient occlusion and wet road |
|---|---|---|---|
| Quality Highest (8x MSAA, Sharp, AO High), wet road, headlights | 105.4 | 69.0 | 26.4 |
| the same without the headlights | 100.4 | 63.1 | 27.0 |
| without either | 100.3 | 65.7 | 23.3 |
| with both and motion blur High | 125.5 | 74.5 | 28.2 |
| Quality High (4x MSAA, Smooth, AO Medium), wet road, headlights | 77.8 | 52.9 | 15.3 |

So the two effects are about 5% of it; the Quality level and motion blur are what to turn down. Not optimised.

### 5w. Soft smoke and sun shafts: looked at, not built (2026-12-26)

- **Soft smoke** (a puff fading where it nears what is behind it): Daytona 2's puffs are pictures whose own alpha falls to nothing at their edges, so
  they meet the road and the car without a line, seen at twice the size (tyre smoke on a grafted Scud course and in Battle on the Edge). Nothing to mend, and it would
  need the depth readable while the translucent polygons, which write it, are drawn. A game with hard-edged cards may want it: the wet road's pass 0 is the depth to give it.
- **Sun shafts and lens glare**: the sun must be in the picture, or just off it. Daytona 2's lights and Scud's stand 60 to 70 degrees over the horizon
  (`M3_PRINT_VPL`; six courses' races), one of Daytona's at 30 in some attract views; the race's picture reaches about 22 over the view's axis. No sun is drawn either.

### 5x. Microtextures (2026-12-28; `MICRO`, `SceneVertex::lod`, `texel.glsl` `micro`)

- Polygon header word 2: bit 4 a microtexture on, bits 5-7 its number, bits 2-3 its least level. Up close, where a texel of the polygon's
  own texture covers more than a pixel of the board's picture, the board mixes in a 128 x 128 grain. We ignored the bits, as MAME does
  (its notes ask whether Model 3 uses them): Daytona 2's road and grass do (1052 of 32471 polygons at a BEGINNER start).
- The rule, from Supermodel (read only; our own code): the eight grains lie in the top left 256 x 512 of the **other** sheet, two across (0, 1 down the
  left, 2, 3 beside them, 4-7 below), in the polygon's own format, always repeated, 2 / 4 / 16 / 256 of their texels to one of the texture's by least level 0-3.
- The level at distance w is log2(w * w / lod), lod = the plane's distance from the eye x the viewport's word 3 x the texel density in header
  word 5's top 24 bits (10.14; 12.12 before Step 1.5). It does not depend on our resolution. Below 0 the grain comes in, half a share a level, halved by each
  least level, at most one half.
- Seen: the fine streaks in the road at speed, as Supermodel's; the road under the car 63 to 75 (grey, BEGINNER). Cost on the HD 620 at 1080p: none
  measurable (28.4 and 27.8 ms). `M3_MICROTEXTURE=0`: off, byte for byte the pictures of before. Water (`water.frag`) does not take it.

### 5y. The textures' own smaller copies (2027-01-02; Cab603 issue #19; `model.frag` `sampled`, `MIPS`)

- **The report**: Daytona 2's ADVANCED checkpoint sign (a board of lamps), seen from afar, lost parts of its letters with Textures: Smooth;
  Supermodel shows the word whole. **Why**: the lamps' dark grid is about as fine as the pixels there, and Smooth's few point samples
  (2 x 2 from 1.25 texels on) missed or doubled its lines. The game has the answer: it uploads each texture with its halved copies (upload types
  0 and 2; `Real3D::upload_texture` always stored them), and the sign's are drawn without the grid, the letters bold. We never read them; MAME does not either.
- **Where**: level L of a texture at (x, y) is at (2048 - (2048 >> L) + (x >> L), 1024 - (1024 >> L) + (y >> L)) of its sheet, down to 8 texels
  on the short side. In the polygon's own format and wrap, so the shader reads them as it reads the texture (the note in 5c that mipmaps do not fit was wrong).
- **The board's level** is 5x's log2(w * w / lod), now worked out for every textured polygon; Supermodel blends the two levels round it, at any resolution (read only).
- **Our rule** (Smooth and Sharp): the level from the pixel's **short** side in texels, never past the board's. The averaging then goes along the
  long side only, and starts at 2 texels, below which the bilinear alone is used. Tried and left: the board's level as it is (softer than before at 1080p:
  the far road's lines, the roofs' shingles); the long side's level with the samples from 1.25 (the grid still broken).
- **Checked**: 73 pictures of four races (ADVANCED, EXPERT, Battle on the Edge, Scud Race Plus) before and after, the 20 that changed most looked at: no texture without
  its copies; far palms and pylons fuller, windows and a lap time board cleaner, Scud's far sea fading to a pale haze at the horizon (its copies are painted paler). RAM the same in all seven regression runs, recompiler = interpreter. Not looked at: the dome and grafted Scud courses beyond the regression runs.
- **Cost**, HD 620, 1080p: Smooth 23.3 to 23.9 ms, Sharp 32.0 to 34.8 (means of 3). `M3_MIPS=0`: the full size only, byte for byte the pictures of before.
  Textures: Arcade is unchanged, full size only: the real board uses the copies there too. Water (`water.frag`) does not read them.
- **On a phone the arcade filter paid for it too** (found in Siren603, 2027-01-02, Pixel 3, Adreno 630, 720 lines, Textures: Arcade): the blend's second read
  hung on `fract(level)` alone, which the driver did not see is always 0 there. Siren603's first case, 4200 frames: 1946 and 1925 pictures, 30 ms each, against 3963
  before 5y; with `FILTER` and `MIPS` in the condition 3955 and 3971, 11.5 ms. The pictures are the same. What only one setting needs must hang on a specialization constant.

## 6. The sound (stage 4; `src/core/sound/`)

- **One 68000 core for two boards.** Musashi is one global CPU; the sound
  board and the DSB2 each keep a Musashi context and swap it in for their
  run (`m68k_bus.h`: `g_m68k_bus` is the board whose 68000 runs; the
  memory and interrupt-acknowledge callbacks go to it). The interrupt
  acknowledge is now a handler (`m68kconf.h`), so the DSB2's held timer
  interrupt clears when taken; the sound board answers autovector as before.
- **The sound board**: Reel603's (SCSP pair, 68000 at 11.29 MHz,
  44.1 kHz), with the 16 MB sample ROM banking (stage 2).
- **The DSB2** (`dsb2.*`, ours after MAME's `sega/dsb2.cpp`): a 68000 (MAME
  guesses 8 MHz) with a 128 KB program (`dsb_prog.bin`, big-endian; SP
  `0x00F0FFFE`, PC `0x500`) and 128 KB RAM at `0xF00000`. It hears the main
  board's sound serial line: the same bytes as the sound board (MAME wires
  the main board's i8251 TxD to both), into its own i8251 at `0xC00000`
  (odd bytes: `+1` data, `+3` status); a received byte raises IRQ 1, a
  1 kHz timer IRQ 2 (held until acknowledged). Its replies go nowhere (as in
  MAME). It drives the MPEG player through a byte FIFO at `0xE00003`:
  `0x14`/`0x15` + 3 bytes = start address, `0x24`/`0x25` + 3 = end, `0x74`
  = play, `0x84` = stop (low bit: the player number). `0xE80001` reads 1
  (MPEG status). `0xD00001` bit 3 is a bank line for MPEG ROMs over 16 MB
  (none here).
- **The MPEG data**: `dsb_mpeg.bin`, 16 MB of plain MPEG-1 Layer II frames
  (sync words `FFFC`/`FFFD`) at 32 kHz. Decoded by MAME's `mpeg_audio`
  (`src/core/sound/mpeg_audio.*`, copied with its BSD-3 notice; only the MAME
  include replaced), resampled linearly to 44.1 kHz, added to the sound
  board's output. A stream plays from start to end once (MAME does not
  loop either; the program restarts a piece itself, to check in a race).
- **Checked**: the attract (3000 frames, `--wav`): the program sends five
  stops and one play (`D80E02-E8DE42`, ~46 s of stream), 1095 frames
  decoded, music in the spectrum (harmonics, beat, the 16 kHz edge of
  32 kHz MP2), level ~4000 RMS with the sound board, no clipping. The
  window (`build/cab603`) runs both 68000s.
- **Against MAME** (`mame dayto2pe ... -seconds_to_run 60 -wavwrite`, from
  the SINGLE NVRAM): loudness per second from second 13 on equal to ours
  within 1% (2560/2562, 4018/4020, 4790/4793 ...): the DSB2's music, its
  decoding and the balance against the sound board are right.
- **Seconds 4-11 (the intro) differ, and MAME is the one that is wrong.**
  MAME plays a loud ~7 s MPEG piece there (`78C136-7A7C76`); ours plays
  none. The game sends `AE 10 00` at 4.59 s (both). The DSB2 program's
  receive interrupt (level 1, vector -> `0x110`) reads the i8251's data
  once, stores the byte in a ring at `0xF00000` (pointer at `0xF01004`;
  bytes other than `AE`-led ones are echoed out of its own transmitter,
  waiting on TxRDY), then `move #$2000,SR` and `rte`. In MAME the handler
  runs twice for some bytes (its read tap: `AE`, `10`, `02`, `7F` read
  twice, ring `AE 10 10 00 AE 02 02 7F 7F`; ours `... AE 10 00 AE 02 7F`):
  MAME's interrupt line is still up when the handler lowers its mask
  (MAME's i8251 clears RxRDY on the read, so the second read is a second
  interrupt). The program then sees `AE 10 10` = play music 10 hex. On the
  board the 8251 drops RxRDY at the read and each byte is taken once: `AE
  10 00` = no music (ours: stops both players, `84`/`85`). Found by
  comparing the DSB2's RAM in both at 4.5 s (equal) and 4.7 s
  (`tools/mame/dsb2_ram.lua`, `M3_DSB_RAM_AT`), the FIFO and UART reads
  (`tools/mame/dsb2_fifo.lua`), and the handler (disassembled with
  Musashi's `m68k_disassemble`, a scratch tool). The SCSP key-ons through
  the intro are the same in both (`tools/mame/scsp_keys.lua`,
  `M3_SCSP_LOG`): slots streamed from 8 KB loops in RAM (`x836`, SA
  `0x6E000`, `0x6C000` ...), same registers, same times (5.221 / 5.224 s).
- **The MPEG FIFO**, as our logs of a race show (MAME knows only start,
  end, play, stop; Supermodel's handler was read to check the volume and
  loop idea, nothing taken): `14`/`15` + 3 bytes start, `24`/`25` + 3
  end, `74`/`75` play, `84`/`85` stop, the low bit the player (4 or 5;
  the game alternates them per piece). `A0-A7`/`B0-B7` + 1 byte: volumes,
  `Bn` left and `An` right, linear, `FE` loudest: player 4 uses `B0/A1`
  and `B4/A5`, player 5 `B2/A3` and `B6/A7` (two pairs, front and rear
  speakers we think; we mix the louder of each side). The game fades a
  piece out in steps of `10` every 120 ms (`EE`, `DE`, ... `02`, `00`),
  then stops it. **A start address written for the playing player is its
  loop**: the select music plays `B1427A-BCBB80` and 0.64 s later gets
  start `B2F6FA`: at the end it goes on from `B2F6FA` (checked: music 0A
  for 105 s loops twice, the loudness per second repeating exactly). `64`/
  `65` before a play: unknown, ignored. The data byte of `Ax`/`Bx` must not
  be read as a command (MAME's parser would: `B2 75` would play).
- **The music list** (`cab603_headless --dsb-track N --seconds S --wav F`: the
  DSB2 alone hears `AE 10 N` after 1 s; MPEG-1 Layer II, 32 kHz stereo,
  128 kbit/s): 01 `0109E8`, 02 `1214AA`, 03 `2BC7AC`, 04 `3CDDAE`, 05
  `D80E02` (the attract, 68.9 s, no loop), 06 `5177B0` (BEGINNER's race,
  105 s), 07 `7CD0B4`, 08 `8DF436`, 09 `A29978`, 0A `B1427A` (the select
  screens, 47 s), 0B `C4213E` (name entry), 0C `CC9380`, 0D `6B2AB2`, 0E
  `E8DE44`, 0F `76FF34`, 10 `78C136` (7.1 s: MAME's intro piece), 11
  `7A7C78`, 12 `F458C6`. 02-04 and 06-0A set a loop start. Not listened
  to (by us).
- **Which the game plays** (`M3_LOG_DSB`, races of 14000 frames with the
  gas held; the course is picked by the wheel's **position** on COURSE
  SELECT, not by moving it: `a0=90` advanced, `c0` expert, `d8` MIX; full
  left beginner): 0A the selects, then the course's music (06 beginner,
  07 advanced, 08 expert; MIX began with 07), then 0B (name entry) or 10
  (expert's run ended), 09, 05 (the attract). **Never heard** in these
  runs: 01-04 (full tunes, 70-105 s from their sizes at 128 kbit/s), 0C,
  0D, 0E, 12 (~47 s), 0F (7 s), 11 (9.5 s). Not run: the dome (VIEW held
  on course select), a won race, grand prix / endurance modes; some of
  the unheard ones may be theirs.
- Serial commands seen (M3_LOG_DSB): `AE 10 nn` goes to the DSB2's program
  (`nn` = 00 no music, 05 the attract's music at D80E02); `A0 ..` are the sound
  board's (as in Bass). In a race (`--press` coin, start, gas) two streams
  play: `B1427A-BCBB80` (the select screens), then `5177B0-6B2500` (the
  race).
- **Not checked**: by ear (the maintainer); a race long enough to loop its music
  (BEGINNER's ends on time before 105 s with the scripted inputs).
- **The mix (2026-12-05)**: the maintainer found the effects far too quiet
  against the music at 100 / 100 (SUPER BEGINNER and Daytona's own races
  alike). Measured (`cab603_headless --music-volume 0` / `--sfx-volume 0`,
  added for this; BEGINNER race, 6 s windows from 30 s): effects alone
  ~550-1250 rms, music alone ~2250-3650: effects 12-14 dB under. **Ours
  was MAME's balance**: MAME's `-wavwrite` of the same race is within ~1%
  of our full mix in 12 of 13 windows (3435/3413, 3719/3702 ...). Both
  games write SCSP register 0 = `030F` (PE) / `0300` (Scud, early): bit 8
  is the **18-bit DAC mode**. MAME then outputs the 18-bit sum scaled to
  the 16-bit level (the same as 16-bit mode); Supermodel outputs it at 4x
  (the whole 18 bits), and its source says the music's volume is balanced
  to that level. What the cabinet's amplifier does is not known; we take
  Supermodel's 4:1 (the maintainer's report agrees). So: the SCSP in 18-bit mode
  gives its 18-bit level (`scsp.cpp`), the sound board halves the two
  SCSPs' sum, the DSB2 and DSBZ80 streams are halved (`MIX = 0.5`, menus
  too): effects x2, music x0.5 of before. After (same race): full mix
  ~1950-2750 rms, effects alone ~1050-2500, peaks 14.6k (SUPER BEGINNER
  17.4k), no sample at the limit (x4 / x1 would clip: the music alone
  peaks at 23.6k). The whole is ~3.5 dB quieter than before. `--dsb-track`
  RMS numbers above and in Cab603's TECHNICAL 15 are from before (now half). Not
  checked: by ear (the maintainer, on the 780M PC).

### The sound board's glue (`src/core/sound/sound_board.*`, `m68k_bus.h`; noted 2026-12-17 for the guide's 6a)

- **The map** (the 68000's): `0x000000` SCSP 1's 512 KB RAM (the program's
  first 16 bytes copied there at reset: the vectors, as MAME), `0x100000`
  SCSP 1's registers, `0x200000` SCSP 2's RAM, `0x300000` SCSP 2,
  `0x400000` the control word, `0x600000` the 512 KB program, `0x800000`
  8 MB of the samples: the lower half, or with bit 4 of the control word
  the upper one (ROMs over 8 MB: PE's 16, Scud's 12; "The sample ROM's
  upper half").
- **The pace**: one SCSP sample per 256 cycles of the 68000 (11.2896 MHz,
  44.1 kHz); the main board's bytes go into SCSP 1's MIDI port one every 14
  samples (10 bits at 31,250 baud); SCSP 1 interrupts the 68000, SCSP 2's
  interrupt and MIDI out are not wired. The two SCSPs' sum is halved (6
  "The mix").
- **One Musashi core** serves every 68000: each board (`SoundBoard`,
  `Dsb2`, the second `SoundBoard` for Scud's effects) keeps a Musashi context and an `M68kBus`;
  `run` swaps its context in and sets `g_m68k_bus`, where the memory and
  interrupt-acknowledge callbacks go.
- **Alone** (no main board): `play_track` (the jukebox: FF at 0.5 s, the
  game's set-up bytes at 1 s, `A0 10 nn` at 1.75 s) and `start_alone`
  (Scud's effects beside Daytona's board, Cab603's TECHNICAL 15); replies dropped.
- **Measured for the guide (laptop, 2026-12-17)**: the select music alone
  (`--dsb-track 0x0A --seconds 110`) repeats its loudness per second every
  40 s from 47 s (its loop start `B2F6FA`); a 4200-frame race's WAV with
  the sound thread lines up with `M3_SOUND_INLINE=1`'s 767 samples later
  (one frame, 17.4 ms; the samples are not equal one for one); 16.0-17.6 s
  against 20.3-20.6 s inline.

### The sample ROM's upper half: bit 4, the whole window (2026-12-22; `SoundBoard::set_ctrl`)

- **Report**: in Daytona USA 2 the Hornet's own engine is not heard, only the
  cars passing by; the other cars' in-car view the same.
- **What was wrong**: `set_ctrl` followed MAME's `model3snd_ctrl`: bit 5 of
  the control word (`0x400000`) switched `0xA00000` / `0xE00000` between
  +2 / +6 MB and +8 / +10 MB, `0x800000` fixed. PE's program writes
  `20-2F` nearly always and `37`, `3B`, `3D`, `3E` for a few streams: **bit 5
  is always set, bit 4 is the one that changes**. So the upper half was never
  read (and 12-16 MB had no place in that map at all), and those streams
  played whatever lies 8 MB lower.
- **Now**: bit 4 shows the upper 8 MB in the whole window
  `0x800000-0xFFFFFF`, as Supermodel's board also behaves. ROMs of 8 MB
  ignore it; past the end of Scud's 12 MB reads 0.
- **What those streams are**: the main layer of the player's engine. The
  engine is three SCSP slots started at the green flag, pitch and level
  following the speed. The Hornet's reads `0xE00000` up with bit 4 set (ROM
  14 MB), the normal car's `0xDE0000` up (ROM 13.9 MB, across 14 MB).
- **Measured** (BEGINNER, automatic, the autopilot, those three slots alone,
  rms per second from 57 s): the Hornet ~530 before, ~2060 now; the normal
  car ~1200 before, ~2000 now.
- **MAME has the same fault**: the same drive replayed there writes the same
  pitches, levels and pans to the three slots, through its own bit 5 map.
  v0.1.16's recording was byte-equal to v0.1.18's: not the core split.
- **Others**: Scud Race Plus never set bit 4 in a 4000-frame race (its
  recording byte-equal with either map); Daytona 2 (Battle on the Edge)
  neither. Test: `core603_tests sample_bank`. By ear: better (the maintainer,
  2026-12-22).

### The engine's own volume (2026-12-22; `Scsp::engine`, `SoundBoard::tag`, `BoardHooks::engine_samples`)

- **Report** (the maintainer): the announcer and the team's radio too low,
  the engine too loud. One Effects slider scaled them all.
- **What a slot plays**: the 68000 copies every voice from the sample ROM
  into 8 KB loops of the SCSPs' RAM and the slots are given out in turn, so
  neither slot nor RAM address says what it is. `SoundBoard` remembers, for
  each 512 bytes of the two RAMs, the sample ROM address last read before
  they were written (`from1`, `from2`): a slot's ROM address is that of the
  piece it is playing from.
- **`M3_VOICE_LOG=S`** prints each key-on's voice: chip and slot, time,
  length, ROM range, pitch range, loudness (a long voice every S seconds, 5).
- **The gain**: a game gives its engine's places in the ROM
  (`BoardHooks::engine_samples`, asked at load); a piece filled from one is
  marked, and a slot playing a marked piece takes the engine's share, before
  its direct and its effects-DSP sends. The louder of the two sliders scales
  the board's whole output, the slots only the difference: with both equal
  (or no places given) the sound is as before.
- **Settings**: `engine_volume`, a slider "Engine" under Effects where the
  game's `ProgramText::engine_help` is set. Without the line in
  settings.ini (`Settings::first_engine_volume`) the engine is half the
  effects, and effects still at the old default 80 become 100. Headless:
  `--engine-volume N`.
- **Checked** (PE, BEGINNER, music off, rms per 2 s): the engine alone is
  silent up to the green flag, then 1430-2470; the rest alone 200-1420 in
  the race. By ear: not yet (the maintainer).
- **Another game's sound on it, and voices louder** (2026-12-23, for Siren603; `Scsp::kind`): the slider's name is
  `ProgramText::engine_label` ("Siren" there), and with `engine_half` false it starts where the effects are and leaves them.
  `ProgramText::music_label` names the Music slider the same way (2027-01-02): "Menu music" in Siren603, whose game's tunes come with the effects.
  `BoardHooks::voice_samples` gives places in the ROM and a gain, 1.7 say: those voices are played that much
  louder than the other effects, by the same marks. A game that gives neither: the sound as before.

- **The voices' own slider** (2026-12-28; `Model3::voice_volume`, `voice_volume` in settings.ini, `--voice-volume N`): "Voices", between Effects
  and Engine, where `ProgramText::voice_help` is set. 50, the middle, is the game's level times the `voice_samples` gain, 100 twice that
  (gain 2: 25 the game's own level, 100 four times it). Not chosen yet: half the effects (`Settings::first_voice_volume`; 50 with those at 100), so the
  gain is heard without touching it. Voices over 1 are raised in their slots only, the rest is not turned down for them; the sum is clamped at 16 bits. No help text: the
  voices go with the effects, as before.

### Volume above 100 (2026-12-30; `sound/limiter.h`, `run.cpp` `put_audio`, `apply_volume`)

- **Asked** (Cab603 issue #6): the whole still too quiet at Volume 100. The mix leaves room by itself ("The mix" above: a race peaks near 16k of 32k).
- **Volume goes to 200** (`Settings::VOLUME_MAX`, `FrontEnd::slider_max`; the other sliders to 100). Up to 100 it is the SDL stream's gain, as before; above,
  the stream stays at 1 and `m3::Limiter` makes the samples louder on their way to the device, the peaks held under full scale: it hears 88 frames (2 ms) ahead,
  the gain comes down over those and goes back up over ~0.15 s, the same for both sides. At 100 and below it only delays by the 2 ms (samples unchanged), so crossing 100 leaves no gap.
  `put_audio` comes from either thread: a mutex; `clear_audio` empties the limiter too. The logo's pop has its own stream, 100 at most.
- **Headless**: `--volume N`, on the `--wav` only (100, the default: the file untouched).
- **Measured** (BEGINNER to frame 5400): Music 70, Voices and Engine 50: 200 is +6.0 dB, peak 32704, the limiter never needed. Every slider at 100: +5.9 dB, 479 samples
  would have clipped, none did; the gain 0.73 at the least, more than 1 dB down in 0.8 % of the loud moments. Scud Race Plus: +6.0 dB, peak 31816.
  Test `limiter` (`core603_tests`). Not checked: by ear.

### The list of effects: every command played (2026-12-27; `M3_SOUND_SCAN`)

- An effect is `A0 bank n` on the sound board's serial line. `M3_SOUND_SCAN="SETUP|FIRST-LAST"` (headless) starts the board alone
  (`start_alone`), sends every n 0-7F of the banks given one after another, and prints those that sound: peak, length, "goes on" when still heard
  after 8 s (the board is then started again). About 5 s a bank when nothing sounds, up to 40 s for a full one; several processes at once are fine.
- Give it the game's own set-up bytes (`M3_LOG_UART`, those before the first `A0 1x`). The banks a race uses are not all there are: Daytona 2's
  own runs used 11-15, the scan found 16-1B full too.
- **A row that plays** (`GameRow::press`): a CHOICE whose press gives the game dir 0 while left / right and its arrows step, for a sound test.
  A game's page opened from Settings has the arcade look as well (`arcade_menu`; it had only those opened from the main menu).

### One 68000 core, several threads (2026-12-21; `m68k_bus.h`, `sound_board.cpp`, `dsb2.cpp`)

Each board swaps its Musashi context in for its run, but nothing stopped
two threads using the one core at once. `Model3::power_on` resets the
sound board (`m68k_init`, `m68k_pulse_reset`) on whatever thread powers
the board on: the menus' logo run does so twice on the PREPARE thread,
while the game thread may run a menu-music board (Cab603's DSB2s,
Reel603's second sound board) and the board's sound thread its own. Seen
once in Reel603's window: a first start's menu music silent for its whole
run (not repeated in three runs after). Now `m68k_lock()` (a recursive
mutex) is held by `SoundBoard::reset` / `run` and `Dsb2::reset` / `run`:
the boards take turns; the outside of a run is unchanged (the live core
always holds the saved context of `g_m68k_bus`).

### The sound on its own thread (2026-12-11; `Model3::SoundWorker`, `model3.cpp`)

- **Why**: the sound boards (Daytona's SCSP and 68000, the DSB2 or DSBZ80, Scud's
  race tunes and SB's special board) ran line by line on the game thread, ~23%
  of a frame on the Pixel 3 (TECHNICAL 17 phase 1). The maintainer chose
  (2026-12-11) to run them on a thread of their own on every platform.
- **How**: in frame N the main CPU's UART bytes (`0xF0080000`, offset 0) are
  recorded with their line (`snd_writes`) instead of being handed over. At the
  start of frame N+1 they go to the sound thread, which runs frame N line by
  line (each byte given before the samples of its line, as inline) while the
  main CPU runs frame N+1. At the end of frame N+1 `sound_wait()` waits for it
  and takes its samples into `audio` and its replies (`to_main`, tagged with the
  line that made them) into `snd_replies_due`; in frame N+2 a reply becomes
  readable from the line after the one that made it (`uart_ready` /
  `uart_reply`). So the sound lags one frame (~17 ms) and replies two frames
  (~35 ms). The thread is idle between frames: the menus, the graft
  (`dsb.swap_*`, `race_tune`), `special_sounds`, the volumes and `reset()`
  touch the boards only then, without locks. The thread starts with the first
  frame run with sound; `--no-sound` and unseen runs (`sound_enabled` off)
  stay inline, as before.
- **`M3_SOUND_INLINE=1`**: the old way, the sound on the game thread (to
  compare with MAME or with recordings made before).
- **Checked (laptop)**: runs repeat byte for byte (RAM and the WAV, two runs);
  the main RAM after a 4000-frame PE race is the same as inline, and the same
  for Scud Plus and Battle on the Edge (so the replies' lag does not change the
  game here); the sound's level per frame matches inline one frame later
  (difference ~4% of the level, against ~15% unshifted); the window's sound
  has no gap (the same 0.6 s silence of the game's own as inline); a linked
  headless race (two cabinets, /02). Speed, 4000 frames with sound, one at a
  time: PE 21-23 s against 26.5 s inline; Scud 20.0 against 23.9; BotE 21.4
  against 23.6.

## 7. Speed: the poll-loop skip (`src/core/cpu/ppc.cpp`)

The game spends most of its time waiting. Sampling the PC at each run
slice's end (`cab603_headless --pc-hist F`) in the attract: 65% at
`0x4CA2C-0x4CA34` (`mfdec`, `cmpwi`, `blt`: wait while DEC < 0, until an
interrupt handler reloads it), ~5% at `0x4CA44-0x4CA50` (wait for a RAM
byte that an interrupt handler changes), ~10% at `0x2B6C-0x2B84` (wait for
the Real3D DMA's busy bit, `0xC200000C`, with a time-base timeout).

The skip (`Cpu::skip_poll_loop`, on unless `M3_NO_POLL_SKIP`): at a short
(<= 9 instructions) backward conditional branch without the CTR,
- the loop body must be pure (`poll_loop_pure`): only `li`/`lis`/`addi`,
  logical immediates, `rlwinm`, `add`/`subf`/`and`/`or`/`xor`, compares,
  `lbz`/`lhz`/`lha`/`lwz` (+ indexed), `mftb`, `mfdec`, and conditional
  branches out of the loop. Every register the loop writes must be written
  before it is read in a turn (two passes: first the set written, then the
  reads), so counters and pointers (e.g. a `strlen` at `0xB9BD8`) are not
  pure. No stores.
- two turns in a row must have run straight (the cycle count advanced by
  exactly the loop's length) and read no device with side effects (the bus
  counts device reads in `io_reads`; the board takes back the DMA status
  read, which has none).
- no exception may be waiting (EE on and DEC just passed zero or the line
  up): it comes first. (Missing this was the last difference found.)
- the jump goes in whole turns to the first of: the slice's end (where the
  board raises its interrupts), DEC reaching zero (EE on), `wake_at` (the
  DMA's busy end).
- a loop may leave by time alone (a delay on the time base at
  `0x5438-0x5444`, a timeout): the body is pure, so one turn is run as if k
  turns had passed and everything is put back (`exits_after`); halving
  finds the first turn that leaves, and the skip stops just before it.
- a **rotated** loop (a register read before the turn writes it, e.g.
  0x4c9a0 `cmplw r2,r0; lbz r2,0(r3); beq`) that reads no timer is pure
  **at a fixed point** (`POLL_FIXED`, 2026-12-12): before each skip one turn
  is run (`fixed_point`, state put back); if it leaves every GPR and CR as
  they were, with no device read and no exit, every later turn is the same
  one until memory changes, and the skip goes on as above. A counter or a
  pointer (the `strlen`) never passes. Section 8 "The poll skip for
  rotated loops".

**Checked**: the PC at every slice end (425,095 of them in 1000 frames) and
the whole RAM at frame 1000 are the same as the interpreter's without the
skip (`M3_PC_FILE` + `--pc-hist 0`, `--dump-ram`, `cmp`). Earlier versions
did differ, and these tools found each fault: the time-base delay skipped
to the slice end (the boot ran 11 frames late), the `strlen` counted as
pure, the skip over a just-pending DEC exception. Speed: the attract from
~45-50% of real time to ~110% on this laptop (73-78% of the cycles
skipped).

The check (skill `check-exact` 1) must run the "on" side with
`M3_NO_POLL_SKIP` unset, not empty: any `M3_NO_*` set at all, even to "",
turns its switch off. The skill's loop set it empty for both runs (found
2026-12-12, so for a while it compared the skip off against itself);
it now uses `env ${v:+M3_NO_POLL_SKIP=1}`.

Debug switches: `M3_POLL_LOG` (each loop's verdict), `M3_POLL_ONLY=hex`
(skip only that loop head), `M3_SKIP_LOG=cycle` (each skip from then),
`M3_PROGRESS=N` (3D frames and DMA runs every N frames), `M3_STATE_AT=F`
(CPU state at frame F's start), `M3_PC_FILE` (with `--pc-hist`: the PC and
cycle count of every slice to a file, a marker per frame).

## 8. The recompiler (stage 5; `src/core/recomp/`)

**Where the code is** (`M3_CODE_MAP=FILE` in `cab603_headless`, a debug trace
of every word run): in a 3000-frame scripted race the game runs 65,238
distinct words, all in work RAM (`0x100-0xBB000`, plus two small pieces at
`0x55D000`), and the boot ROM's few lines at `0xFFF0xxxx`. No word run was
ever changed afterwards (the program is copied to RAM at boot, then left
alone). Only the CPU writes work RAM (the board's DMA goes to the Real3D).

**Design** (ours): blocks are translated when hot, on the player's machine.
- `ppc_emit.*`: one **basic block** (from its entry to its first branch, or
  to the first instruction we do not translate; at most 64; within a 64 KB
  page) becomes a C function `u32 f(struct ctx*)`. Registers used are
  loaded into C locals and the written ones stored back at every exit.
  Each instruction does exactly what the interpreter's does.
- **Device accesses** (any load or store that is not on a fast page, or
  crosses one) are made by the translated code itself: `ctx->rd/wr` bring
  the CPU's clock to that instruction (`tick`, devices read the cycle
  count), set the PC as the interpreter has it while running the
  instruction (pc + 4), call the bus as the interpreter's load or store
  would, and the block leaves right after it (`ctx->io`), so an interrupt
  raised or a page remapped by the access is seen at the next instruction,
  as in the interpreter. The dispatcher ticks the rest (`k - synced`).
  In `M3_JIT_CHECK` they are off (the block would touch devices twice);
  `M3_JIT_NO_IO` turns them off too. Race: 74-78M device accesses made
  this way, none left to the interpreter.
- **The contract** that keeps it exact: the function runs instructions
  0..k-1 and returns k. If it stops early (k < len) instruction k has done
  nothing, and the interpreter runs it: a store into a 64-byte line holding translated code,
  FP with MSR[FP] off, a `twi`/`tw` that traps. The time base and DEC are
  not moved inside (the caller ticks k); `mftb`/`mfdec` add the
  instructions run so far. Never translated: `sc`, `rfi`, `mtmsr`,
  `mtspr` DEC/TB/BATs, `lwarx`/`stwcx.`, string ops, `mtsr`, and the
  `addic.`/`bne` delay loop the interpreter skips (TECHNICAL 7).
- **The dispatcher** (`Cpu::run`): at each instruction, if a block is
  ready there and its whole length fits before the slice's end and before
  DEC can pass zero with EE on, it runs. So interrupts are taken at the same
  instruction as by the interpreter. After a block ending in a short
  backward `bc` taken, the poll-loop skip is tried exactly as after the
  interpreter's `bc`. A block that ran to its end goes straight on to the
  next ready block ("Block linking" below). A block start is counted only after a branch, an
  exception, a stop or an untranslated instruction (no copies of a block's
  tail); at 8 counts (`M3_JIT_HOT`) it is asked for.
- `jit.*`: the worker thread(s) take requests in batches (up to 400),
  emit C (one prelude per batch), compile with **c2mir**, link with MIR's
  generator (`MIR_set_gen_interface`, optimisation level 2, `M3_JIT_OPT`;
  measured on the race with every block compiled first: -O2 383%, -O1 348%,
  -O0 277%, while -O1 compiles only ~15% faster),
  and hand back function pointers; the game thread installs them at its
  next run slice if the words in memory are still the ones translated.
  `sqrt` and `d2_fctiw` are the only imports. Workers: one below 8
  hardware threads, else half of them less one, at most 4
  (`M3_JIT_THREADS`); niced to 10 on Linux (`M3_JIT_NICE`). On this laptop
  (2 cores, 4 threads) two workers compiled the cache faster (11.8 s
  against 19) but shared the cores with the game: the boot ran 50% of
  real time with two, 79% with one. Niceness made no difference there.
- **Code written**: `Cpu` keeps a bit per 64-byte line of RAM holding
  translated code; the interpreter's stores check it and drop every block
  over a written line (none happens in the race). Translated stores to such
  a line stop before the store instead.
- **The cache** `cache/<set>/blocks.bin` (made from the ROM: never shared;
  `M3_NO_JIT_CACHE` off): the words of every block made, in the order first
  asked for, written at exit. At start they are compiled ahead; each is
  put in as soon as it is compiled if its code is in memory (else parked
  until the game asks for it); a block asked for while still in the queue
  moves to its front. Their machine code is kept too, beside it
  (`code-<os>-<arch>.bin`, "The kept code" below): only blocks missing
  from that file are compiled at start.
- `-ffp-contract=off` for the whole build: GCC must not fuse a*b+c in the
  interpreter where MIR does not (exactness on FMA machines, ARM64).

**Checked**:
- `M3_JIT_CHECK=1`: each block's first two runs are compared with the
  interpreter from the same state (registers, all of RAM, every other
  writable page). 600 frames from power on: 8,766 runs, 0 differences
  (after the check itself was made to restore backup RAM, which the boot's
  memory test and a counter write).
- End to end, as for the poll skip (section 7): the 3000-frame scripted
  race with and without the recompiler (`M3_NO_JIT=1`), with and without
  the cache: the PC and cycle count at every slice end, and the whole RAM
  at the end, are equal.

**Speed** (this laptop, headless, the 3000-frame scripted race, no sound;
MAME is no longer running in the background, which slowed the numbers in
5a and 7: the interpreter alone is 177% now, not 155%): first run (no
cache) 275-315%, later runs (cache) ~320%, 94% of the instructions run
translated. The window (`build/cab603 --size 960x540 --unthrottled`, sound,
the same race, cache warm): 183% of arcade speed (was 84-90%); game
thread: board 19.6 s, scene 8.4 s for 3000 frames. A race picture checked
by eye at frame 2900. Block check over the whole race: 21,639 runs, 0
differences. Compile: ~1.1 ms a block (c2mir 0.4, MIR's generator 0.75 at
-O2, 0.35 at -O0); ~11,500 blocks = ~13 s on one worker thread, done during
the boot when the game runs in real time. What the interpreter still runs:
~77M instructions after a stop (device accesses), ~4M never translated.

**Steady state** (`M3_JIT_WAIT=1`: the cached blocks compiled before the
game starts; the race then runs 99.6% translated): 383% of real time with
device accesses translated, 352% without (`M3_JIT_NO_IO`). Checked exact
by `tools/dev/jit_exact.sh` (the PC-file + RAM comparison in one command).

Debug switches: `M3_NO_JIT`, `M3_JIT_CHECK`, `M3_JIT_WAIT`, `M3_JIT_NO_IO`, `M3_JIT_NICE=n`, `M3_JIT_HOT=n`, `M3_JIT_OPT=n`,
`M3_JIT_THREADS=n`, `M3_JIT_DUMP=FILE` (the C of every batch, appended),
`M3_JIT_TIMES` (each batch's c2mir and generator times), `M3_JIT_NEVER`
(each block start that cannot be translated, with its word),
`M3_NO_JIT_CACHE`, `M3_CODE_MAP=FILE`.

**Regions, tried and not adopted** (branch `regions-experiment`): one
function for all the blocks reachable from an entry through direct
branches (going on after calls and untranslated instructions; a `switch`
on the entry so every block start is an entry; stopping at other regions'
block starts, which cut the code compiled twice from 4.6x to 1.12x; the
budget passed in and checked per block; leaving at a pure poll loop's
branch back so the skip is still tried, which is safe for other loops: a
stale record cannot fake two straight turns). Exact (block check). But the
race with everything compiled went only 383% -> 394%: the functions ran
7.8 instructions per call against 5.5 for blocks, as calls, returns and
device accesses end most of them (the game's code is many small
functions), while MIR took 2.3x longer per instruction on the bigger
functions (49 s of compiling against 22; at -O1 375% and still slower to
compile). What would pay: calls between translated functions on the host
stack (a `bl` to a ready entry called directly, its `blr` returning when LR
is the expected address), not tried yet.

**Profile** (gprof, `build-prof`, race with everything compiled; samples in
translated code are not counted): `Cpu::run` (the dispatcher) 3.5 s of
14, `Model3::read64` 1 s, the RTC read 0.4 s, the poll skip 0.3 s.

**The boot is the slow part in real time**: in its first 200 frames it
reads the RTC 64M times (`0xFE140000`, a mirror of `0xF0140000`: it times
the CPU against the RTC's seconds, ~500k reads a frame) against 26k device
accesses a frame in a race (`M3_IO_HIST=1`: device accesses by 4 KB page).
The RTC now comes first in `read64`: the boot with everything compiled
95% -> 114% of real time. The window (`M3_LOG_LATE=1` prints each time
the game thread gave up time for running slow; the summary counts them)
at normal speed on this laptop: ~1.5 s given up between frames 90 and 185
(the boot's tests, while the compiler thread compiles the cache on the
same two cores), none in the attract or the race.

**Across a power on** (`Jit::power_on`, called by `Model3::power_on`
before the RAM is cleared): every installed block goes back to the
parked list with its compiled code and its words, and every entry is
cleared; a block becomes hot again, its words match, it is in at once.
Answers asked for before the power on are parked too. Checked:
`M3_REBOOT_AT=1500 tools/dev/jit_exact.sh 3200` (`cab603_headless` powers the
board on again at that frame) is exact, with 3169 blocks kept and 2
compiled after it. Before, the board made a new Jit, which compiled the
whole cache again (~11 s on this laptop) after MAIN MENU.

### The recompiler's memory (bug 18, 2026-12-09; `src/core/recomp/jit.cpp`)
- **Found** from the maintainer's F10 dumps (780M PC, 16 min of play: MEDIUM after
  SB, EXPERT, BEGINNER): the process held 20.2 GB (peak 22.4) of 24 GB, no
  memory or swap left; the board ran at 57 frames a second, the pictures
  fell to 5-10 a second (the picture thread waiting on the GPU, which
  shares system memory, at its lowest clock, 7-14% busy). `game.txt`:
  58,073 blocks ready. Headless, the same climb: 0.7 MB a frame in a
  plain race, ~120 MB a second with `--gpu` on MEDIUM (11.8 GB by frame
  9000); a malloc shim (LD_PRELOAD, backtraces of big allocations) put it
  in MIR (`reg_alloc`, `MIR_link`, `c2mir_compile`) on the `jit N`
  threads, in glibc's per-thread arenas.
- **Cause**: each recompiler thread kept one MIR context for its life and
  compiled every batch (up to 400 blocks, with the prelude) into it as a
  new module; MIR keeps each module's items, IR and c2mir's leftovers
  until the context is finished: ~340 KB a block (10,800 blocks: 3.7 GB).
  Every board's recompiler did it (the game's, and each pack maker's).
- **Fix**: a context per batch, finished once the batch's code is made.
  Two things must outlive it:
  - the machine code: the context gets our code allocator (`kept_code`:
    mmap / VirtualAlloc, mprotect / VirtualProtect, and an unmap that does
    nothing); MIR is built with `MIR_CODE_RESERVE_SIZE=0` (CMakeLists)
    so a context does not reserve 128 MB of address space;
  - the module's data items: c2mir turns float constants compared from
    memory (fctiwz's `b >= 2147483648.0`) into data items `.lcN`, and
    MIR's x86-64 code reads them in place: for these reserved names the
    address is `item->u.data->u.els`, inside the item's own `MIR_data`
    record (`mir-gen.c` `get_ref_value`), not `item->addr`. The context's
    allocator (`ctx_alloc`) frees everything but the records and sections
    of the batch's data items (`keep_data`, a few bytes a batch). Before
    this, the check failed 40-80 blocks a run (fctiwz results 0x7fffffff /
    0x80000000 from a freed constant), varying with heap reuse.
- **How the data reads were found**: freeing nothing passed; fresh
  contexts never finished passed; finishing only `MIR_gen` and c2mir
  passed; `MIR_finish` failed even 4 batches late, and with freed blocks
  filled with junk; ASan quiet (the reads are in translated code). The
  failing block 0xedb4's C held only fctiwz's two double constants.
- **Checked**: `M3_JIT_CHECK=1 M3_NO_JIT_CACHE=1` 600 frames five runs
  (two with `M3_JIT_WAIT=1`): 0 failed; `jit_exact.sh 3000` and the
  reboot run EXACT; Windows build and `win_check.sh jit` same as Linux.
  Memory: the plain 4500-frame race (cache off, 74 batches) 557 MB peak
  (3.8 GB before with the cache on, 27 batches); MEDIUM with `--gpu`
  9000 frames ~1.05 GB flat (11.8 GB before). The ~5 KB a frame still
  seen afterwards: next item (not a leak).

### The leftover memory growth: the cache compiled ahead (2026-12-09; the memory-growth plan)
- **Measured from inside**: `cab603_headless --mem-every N` prints a line every
  N frames: the seconds since the start (`t`, added 2026-12-11: speed per interval), RSS, malloc's heap in use (glibc `mallinfo2` uordblks + hblkhd),
  free in its arenas (fordblks), malloc's own mmaps, the recompiler's
  machine code mapped (`rec::code_bytes()`, counted in `code_map`), blocks
  ready / asked / invalidations (`plat::mem_use()`, `src/core/platform/threads.*`;
  Windows: RSS alone). The window's F10 `history.csv` has `rss_mb` and
  `heap_mb` columns (Cab603's TECHNICAL 9b3).
- **The matrix** (`tools/dev/mem_matrix.sh [FRAMES] [KIND...]`, 30,000
  frames each, out/mem/): attract, BEGINNER race, race after race, Scud
  MEDIUM, the same with `--gpu 480x270`, with sound, with `M3_NO_JIT=1`.
  Heap in use flat in every one (~500 MB; ~770 MB with the GPU; ~390 MB
  without the recompiler). RSS rose only while the recompiler's mapped code
  rose, and levelled off together, at ~40,300 blocks and ~50 MB of code:
  Scud 659 -> 791 MB by frame 15,000, then 790.9 -> 791.3 MB to 30,000
  (the 0.4 MB = the ~70 new blocks asked); with the GPU 1072.4 -> 1072.8;
  interpreter only: flat from frame 2000 (416.0 MB). No renderer, sound,
  per-race or graft growth.
- **Cause**: the recompiler compiles every block in the cache file
  (`cache/<set>/blocks.bin`, ~40,000) ahead, in the background, with one
  thread on a 4-thread laptop (up to 4 on the 780M PC): ~1 block a frame here,
  so it ran through most of a 30,000-frame run. Each block's code (~1.25
  KB, page-rounded per batch) is kept for the program's life, by design.
  Bounded by the cache (it grows only by new blocks asked).
- **And**: the finished MIR contexts' memory stays free inside glibc's
  arenas (~230 MB fordblks after the cache), counted in RSS. The worker now
  calls `malloc_trim(0)` when its queue empties (glibc only;
  `M3_JIT_NO_TRIM=1` not): Scud 791 -> 599 MB, with the GPU 1072 -> 876 MB,
  flat after. `jit_exact.sh 3000` EXACT.

### The kept code: compiled blocks loaded at start (2026-12-12; stage 1b; `src/core/recomp/jit.cpp`)

Every start compiled the whole block cache again (`blocks.bin` holds the
PowerPC words only): ~50 s of three gold cores on the Pixel 3, heating it
into its clock cap before the race (17 "Full speed, stage 1"); ~41 s of
three laptop threads. MIR's IR kept would have saved only ~27% (c2mir 18 s
of 67 s), so the **machine code** is kept: `cache/<set>/code-<os>-<arch>.bin`
(`linux-x86_64`, `win-x86_64`, `android-arm64`; made from the ROMs on the
player's machine, never shared; `M3_NO_CODE_CACHE=1` neither reads nor
writes it).

- **What MIR bakes into code** (read in MIR's source): an item's address
  only through a reference operand (`mir-gen.c` `get_ref_value`): imports,
  data items (c2mir's `.lcN` float constants), and calls to functions it
  did not inline (the call goes to the callee's thunk; x86-64 keeps the
  thunk's address in the function's constant pool, a relative call only if
  in reach); and switch tables (`abs_address_locs`). Everything else is
  relative: x86-64's constants (sign masks) sit in a pool after the
  function, read RIP-relative; ARM64's PC-relative.
- **The check** (`not_movable`, run on every batch): a function whose MIR
  (as inlined; `MIR_gen` restores it after making the code) has no
  reference operand but a call's prototype, no SWITCH / LADDR / JMPI, in a
  module without MIR's own helpers (`mir.*` imports, added while making
  code), can be copied to any address. `M3_CODE_CACHE_LOG=1` prints per
  batch how many are movable and why the others are not.
- **The C made reference-free**: `sqrt` and `d2_fctiw` called through the
  context (`NativeCtx::sqrt_fn`, `fctiw_fn`); the float constants 0, 1,
  2^31, -2^31-1 read from `NativeCtx::k`; `codehit` without its loop
  (three 64-byte lines at most: `stmw` writes <= 128 bytes).
- **Calls MIR leaves in**: MIR stops inlining once a function has grown
  1.5x past 200 instructions, which a block's prologue reaches soon: with
  the helpers as inline functions 40% of the 43,000 blocks kept a call to
  one (blocks of 8+ instructions in 85-98% of cases). Until stage 5a step 2
  those blocks called the helpers through a table in the context (the
  `indirect` form); now the helpers are macros and nothing is called (below,
  "The helpers as macros"). The old note that lifting the inline limit gave
  wrong code at 0x34bdc was C's strict aliasing in c2mir, not the limit.
- **Capture**: `code_map` notes the maps MIR asks for during the batch
  (one context per batch, so they hold only its code and thunks); a kept
  block records its map and the offset of its code (`call_addr`, the code
  itself: blocks no longer go through their thunk).
- **The file**, written at exit when code was made (temporary file, then
  `plat::replace_file`): a header (magic, version, a key: FNV-64 of the
  prelude (the context's layout, the helpers), os-arch, MIR's tag from
  CMake `MIR_GIT_TAG`, the optimisation level), each map's bytes (page
  multiples), then per block: pc, word count (top bit: indirect form), map,
  offset, an FNV-64 of the block's C (`emit_block` under a fixed name) and
  its words. Each block's C is made again at load and compared, so an
  emitter change drops just the blocks it changes (seen: the `codehit`
  change dropped all and they were compiled again); a wrong key, short or
  unreadable file: ignored, compiled as before.
- **Load**: one map for all code (`code_map`), written, then read + run
  (`code_protect`; Android allows this for anonymous maps, MIR does the
  same), the instruction cache flushed; maps keep their 4 KB alignment
  (ARM64's ADRP); each block into `done` with serial 0 (installed if its
  code is in memory, else parked, as the blocks compiled ahead).
- **Measured**: laptop PE 40,993-41,060 blocks, 50 MB, loaded in 0.43 s
  (the C hashes included), start 41 s -> under 1 s; BotE 23,273 blocks
  29 MB 0.26 s; Scud 21,477 blocks 32 MB 0.27 s. Windows (Wine) 41,060
  blocks 0.78 s. Pixel 3: 17,937 blocks, 19 MB, 0.53 s; the headless start
  46 s -> 2 s. The first start (nothing kept) 50 s on the laptop (41 s
  before: the second compiles and the hashes).
- **Checked**: `jit_exact.sh 3000` EXACT with the code loaded, with the file
  away (made fresh) and `M3_NO_CODE_CACHE=1`; `M3_JIT_CHECK=1` on loaded
  code no failures; the Pixel 3 loaded vs its interpreter EXACT (3000
  frames); `win_check.sh kept` (made, then loaded) the same pictures and
  EEPROM as Linux. Not yet: the app's start on the phone and the gold cap
  at its race's start.

### Block linking: blocks run one after another in the dispatcher (2026-12-12; stage 5a; `Cpu::run`)

Plan `local/plans/block-linking.md`. The Pixel 3's profile (17 "Full speed,
stage 2") put 17.6% of the game thread in `Cpu::run` between blocks of 6.3
instructions.
- **MIR has no ordinary tail call**: `__builtin_jcall` (`MIR_JCALL`) jumps
  without a return address and is only for functions with no arguments and no
  result that leave by `__builtin_jret` (MIR.md "MIR_JCALL and MIR_JRET":
  for threaded interpreters; c2mir rejects arguments). Our blocks are
  `u32 f(struct ctx*)`, so "a block jumps to the next" in the generated code would
  need nested calls (the host stack growing by a frame a block, up to ~400 in
  a slice of one scan line) or a new no-argument ABI (the context in a global
  register, a MIR-made entry, the kept code taught JCALL / JRET). Not done.
- **Done instead, in the dispatcher**: after a block ran to its end (not
  stopped early, no device access), `Cpu::run` stays in an inner loop: the
  next pc's entry from `ntab`, and if it is ready and fits in the budget it
  runs at once. Leaves the loop as the outer loop would: a device access (`io`),
  a stop before an instruction (`forced`), a block ending in a short branch back
  taken (the poll-loop skip must see each turn: called there as before), no
  ready block, no room. Not with `M3_JIT_CHECK` (the old path, block by block).
- **Why it is exact**: nothing the outer loop checks between instructions
  can change between two blocks. MSR (EE) changes only by `mtmsr` / `rfi`,
  never translated; the interrupt line, `stop` and the page table only through
  device accesses, which end the chain; with EE on, DEC cannot pass zero within
  the budget, and the budget moves by k exactly as the slice's end and DEC's
  zero do (`budget -= k`); blocks are put in only at a slice's start (`poll`)
  and dropped only by the interpreter's stores.
- **The clock once a chain**: the per-block `tick` (an integer divide by
  `tb_divider` on ARM64, a hot spot in `Cpu::run`'s profile) is replaced by
  `pending`, the instructions run and not yet ticked: each block gets
  `tbf = tb_frac + pending` (its time base and DEC reads are the state's
  plus `(tbf + idx) / TBDIV`) and `synced = -pending` (a device access ticks
  `idx - synced`, `io_sync`), and `pending = k - synced` after it; one `tick`
  when the chain ends or before the poll skip. Generated code unchanged (the
  kept code stays valid).
- **Measured**: the race (`jit_exact.sh`'s presses, 3000 frames) 55.9% of
  block entries linked, 70.6% in the BEGINNER race with the autopilot. Laptop
  (headless race 3600 frames, `M3_JIT_WAIT=1`, old and new alternately): no
  change seen (14.6-15.4 s both). Pixel 3: 17 "Full speed, stage 5a".
- **Checked**: `jit_exact.sh 3000` EXACT, with `M3_REBOOT_AT=1500` 3200
  EXACT; `M3_JIT_CHECK=1 M3_NO_JIT_CACHE=1` 600 frames 6732 runs, 0 failed;
  the Pixel 3 3000 frames EXACT against its interpreter; `win_check.sh jit`
  the same pictures and EEPROM. The headless summary prints `linked N (x%)`.

### The helpers as macros: no calls in translated code (2026-12-12; stage 5a step 2; `ppc_emit.cpp` `prelude`)

Plan `local/plans/inline-helpers.md`. The Pixel 3's profile had ~13% of the
game thread in the helpers translated blocks called through the context's
table (`h_codehit` 4.0%, `h_ld32` 2.2%, `h_st32` 1.6%, `h_rs` / `h_fromf` /
`h_fprf` ~3%).
- **Macros, not functions**: the prelude's `bs32` ... `codehit` are
  `#define`s, expanded by c2mir's preprocessor, so MIR's inliner and its
  growth limit are not involved and no block calls anything. An argument used
  more than once is held in a GNU statement expression's local (`({ u32 h_v
  = (v); ... })`, `h_` names no block uses; c2mir accepts them unless
  pedantic); the puns through compound literals of the unions (`((union
  du){ .d = (x) }).u`; parameters named `x`, as `.u` / `.d` would be taken
  for them). The `indirect` form, `helper_table()`, `NativeCtx::helpers` and
  the "compiled again" pass are gone; the kept file is version 2 (old files
  dropped whole). `M3_CODE_CACHE_LOG=1`: every block movable.
- **c2mir's strict aliasing** (found here): c2mir gives each memory access
  an alias class by its C type (`get_type_alias`: every basic type but the
  char types), and MIR takes two classes that differ for memory that cannot
  overlap (`may_alias_p` in `mir-gen.c`). With `st64` and `ld32` inlined in
  one function, block 0x34bdc (`fctiwz`, `stfd` to r1+8, `lwz` from r1+0xc,
  twice) read the old word: `M3_JIT_CHECK` failed there, as when the inline
  limit was lifted before. The game's memory has no types, so after c2mir
  every memory operand of the batch's functions gets alias 0 ("may alias
  anything") before `MIR_link` (`Jit::work`). MIR is not patched.
- **Measured, laptop**: the race (headless 3600 frames, `M3_JIT_WAIT=1`,
  each build its own kept file, alternately) 13.1, 13.1, 13.7 s before,
  11.4, 11.7, 11.7 s after (-12%). Pixel 3: no change (17 "Full speed, stage 5a", step 2). The first start (nothing kept, PE, 600
  frames `M3_JIT_WAIT=1`) 90 -> 149 s, the kept file 52 -> 70 MB (Windows
  66 MB); loading unchanged (<1 s).
- **Checked**: `jit_exact.sh 3000` EXACT with the file made fresh and
  loaded, `M3_REBOOT_AT=1500` 3200 EXACT; `M3_JIT_CHECK=1 M3_NO_JIT_CACHE=1`
  600 frames 6784 runs 0 failed, BotE 4536 and Scud 1395 runs (1200 frames)
  0 failed; `win_check.sh jit` and `kept` the same pictures and EEPROM; the
  Pixel 3 3000 frames (kept code loaded) EXACT against its interpreter.
- **c2mir's "number N is out of range" warnings** (`3u`, `8`, `0xffffu`: a
  few on the laptop, 40-120 a first start on the phone, also before this
  change): c2mir parses the number right and then reads a stale `errno`;
  not set by our allocator (keeping `errno` across `ctx_malloc` / `ctx_free`
  changed nothing). Harmless: the values are right (the checks above).

### The code-hit test with two lookups (2026-12-12; `ppc_emit.cpp` `prelude`, `codehit2`)

Plan `local/plans/arm64-codegen.md` step 1. `codehit(cb, ea, len)` looks up
the translated-code bitmap (one bit a 64-byte line) for the first line
`a`, the last `z` and the middle `k = (a + z) / 2`, so `stmw` (up to 128
bytes, three lines) needs no loop. When `len` <= 64, `z - a` <= 1 and `k`
is `a`: the third lookup is wasted. `codehit2` drops it; the emitter uses
it for every store (1, 2, 4, 8 bytes), `dcbz` (32, aligned) and
an `stmw` of 16 registers or fewer; `codehit` stays for longer `stmw`.
- **Measured**: Pixel 3 race (`ab4.sh`: 3000-7000 with `--drive 2900`,
  kept code each, alternately, gold cap 0) 10.72, 10.69, 10.67 ms a frame
  after against 11.01, 11.35, 11.01 before (-2.9% median); laptop race
  (3600 frames `M3_JIT_WAIT=1`, each build its own folder and kept file)
  12.47, 12.37, 12.74 s before, 12.22, 12.21, 12.19 s after (-2.5%). Kept
  file: laptop 69.9 -> 67.5 MB, phone 25.6 -> 24.9 MB; first start 165 -> 160 s.
- **Checked**: `jit_exact.sh 3000` EXACT, `M3_REBOOT_AT=1500` 3200 EXACT;
  `M3_JIT_CHECK=1 M3_NO_JIT_CACHE=1` PE 600 frames 1198 blocks, BotE 140,
  Scud 2000 frames (race) 2575, 0 failed; the Pixel 3 3000 frames EXACT
  with the code compiled fresh and loaded from the kept file. Windows not
  run (the change is in the generated C only, the same on every system).

### Logical immediates in MIR's ARM64 back end (2026-12-12; `src/core/recomp/mir-patches/aarch64-logical-imm.patch`)

Plan `local/plans/arm64-codegen.md` step 2 (the maintainer's OK to patch
MIR). MIR's ARM64 back end had `and` / `orr` / `eor` only with three
registers, so every mask (the code-hit test's line index and bit, the
page lookup, the swaps' byte masks) cost a `mov` (or `mov` + `movk`)
first: 18.7% of the translated code's samples on the Pixel 3.
- **The patch** (our own, applied to MIR's fetched source by CMake: `git
  apply`, skipped when already applied; its name goes into the kept code's
  key, `M3_MIR_TAG`): pattern lines `and` / `orr` / `eor` `Rd, Rn, #imm`
  (64-bit, operand letter `G`) and `Wd, Wn, #imm` (32-bit, `g`) beside the
  register forms, and `logical_const_p`: a value is a bitmask immediate when
  it repeats in elements of 2-64 bits and an element is one run of ones,
  rotated (a 32-bit value is first doubled into 64 bits; all zeros and all
  ones are not encodable). It returns the N bit (element 64), `immr` (the
  rotation) and `imms` (the element size and ones - 1). The letters are not
  hex digits: the replacement parser reads hex as the opcode.
  MIR's passes keep a constant in an instruction when the back end has a
  pattern for it (`target_insn_ok_p`), so no other change was needed.
- **Checked off line**: every valid (N, immr, imms) decoded by the ARM
  rule (our own decoder) gives 5334 distinct 64-bit and 1302 32-bit values
  (the known counts); `logical_const_p` returns an encoding of each that
  decodes back to it, and refuses 2 million random and near-miss values
  not in the sets; six instructions' words agree with `llvm-mc`.
- **Measured**: Pixel 3 race (`ab5.sh`: frames 3000-7000 with `--drive
  2900`, kept code each, alternately, 90 s rests, gold cap 0) 10.15,
  10.14, 10.18 ms a frame against 10.74, 10.71, 10.75 for step 1 (-5.4%).
  Kept file on the phone 24.9 -> 23.2 MB (-7%: the `mov`s gone). The
  laptop's code is unchanged (x86's back end is not patched; only the
  kept file's key changes, so it is made again once).
- **Checked**: the Pixel 3 3000 frames EXACT with the code compiled fresh
  and loaded from the kept file (`ex4.sh`); `M3_JIT_CHECK=1
  M3_NO_JIT_CACHE=1` on the phone: PE 600 frames 8494 runs 0 failed, BotE
  1200 frames 4482 runs 0 failed, Scud 2000 frames 2779 runs 10 failed:
  the same 10 (blocks 0x4f680-0x4f690) without the patch, a NaN's sign
  (next heading). Laptop `jit_exact.sh 3000` EXACT; Windows builds (the
  patch applied to a clean MIR source).

### A byte-swap instruction in MIR (2026-12-12; `src/core/recomp/mir-patches/bswap-insn.patch`)

Plan `local/plans/arm64-codegen.md` step 3. MIR had no byte swap, so the
prelude's `bs32` (every guest load and store: the game is big-endian) was
c2mir's shifts, masks and ors: 11 ARM64 instructions, 13.6% of the
translated code's samples on the Pixel 3. Our second patch to MIR (after
`aarch64-logical-imm`; both in `MIR_PATCHES`, both names in the kept key)
adds two instructions, `bswap` (64 bits) and `bswaps` (the low 32 bits;
like the other `...S` instructions the upper half is not defined: c2mir
extends where a 64-bit value is wanted), and c2mir builtins for them:
- **Where**: `mir.h` (the codes, after `LDNEG`), `mir.c` (descriptions),
  `mir-interp.c` (MIR's interpreter: dispatch label and a case each),
  `mir-gen.c` (GVN folds a constant operand), `mir2c` (prints
  `__builtin_bswap..`), c2mir (`__builtin_bswap32` / `__builtin_bswap64`:
  one integer argument, `unsigned` / `unsigned long long` result, one
  instruction, usable in a condition like any value; `__has_builtin` knows
  them). Back ends: ARM64 `rev Wd, Wn` / `rev Xd, Xn`; x86-64 `bswap`
  (`0F C8+r`, one operand read and written: in the back end's list of
  instructions whose output is their input). x86's encoder put the `+r`
  register into the first opcode byte; it now goes into the last (the
  only other user, `mov r, imm64`, has a one-byte opcode). Other back ends
  (ppc64, s390x, riscv64) have no pattern: not built here.
- **The prelude**: `bs32(v)` is `__builtin_bswap32((u32)(v))`, `bs16(v)` is
  `__builtin_bswap32((u32)(v)) >> 16` (the low 16 bits swapped, upper
  bits ignored as before), `bs64` is `__builtin_bswap64`. `BS32E` is gone.
- **Making the patch**: `git -C build/_deps/mir-src add -A` with the first
  patch applied, edit, `git diff` (only the new changes), `git reset`. Both
  patches apply in order to a clean clone and each passes CMake's
  `git apply --reverse --check`.
- **Measured**: Pixel 3 race (`ab6.sh`, as step 2's `ab5.sh`: frames
  3000-7000, `--drive 2900`, kept code each, alternately, 90 s rests)
  8.98, 8.96, 8.99 ms a frame against 10.13, 10.18, 10.11 for step 2
  (-11.4%). Kept file on the phone 23.2 -> 20.5 MB.
  Laptop race (3600 frames `M3_JIT_WAIT=1`, each build its own folder
  and kept file, alternately) 10.49, 10.63, 10.73 s against 10.91, 10.91
  s for the build before (~-2%).
- **Checked**: laptop `jit_exact.sh 3000` EXACT, `M3_REBOOT_AT=1500` 3200
  EXACT; laptop `M3_JIT_CHECK=1 M3_NO_JIT_CACHE=1` 600 frames PE 3392
  runs, BotE 1968, Scud 895, 0 failed; the Pixel 3 3000 frames EXACT
  fresh and from the kept file (`ex5.sh`); phone JIT_CHECK (`jc5.sh`) PE
  8484 runs 0 failed, BotE 4533 0 failed, Scud 2726 10 failed (the same
  NaN-sign blocks 0x4f680-0x4f690 as before, next heading); Windows
  build under Wine (`win_check.sh jit`) the same pictures and EEPROM as
  Linux. MIR's interpreter and mir2c cases are not run by us.

### The poll skip for rotated loops; no chain break at loops it never takes (2026-12-12; ARM64 codegen step 4a; `Cpu::skip_poll_loop`)

- **What**: `poll_loop_pure` now gives three verdicts (`POLL_NO`,
  `POLL_PURE`, `POLL_FIXED`). A loop that reads a register before the
  turn writes it (a rotated loop) and reads no timer (`mftb`, `mfdec`) is
  `POLL_FIXED`: before each skip, `fixed_point` runs one turn from the
  loop's head (no tick, state and `io_reads` put back) and the skip goes
  on only if GPRs and CR come back unchanged, with no device read and no
  exit. Then every later turn is the same one until memory changes, which
  happens only where the skip stops anyway (section 7). With a timer read
  a carried value could go stale while time is jumped, so those stay
  `POLL_NO`.
- **The chain**: `skip_poll_loop` returns true for a loop it can never
  take (CTR loop, `bcl`, `POLL_NO`); the chain then clears that block's
  `last_bc`, so later turns of that loop run linked instead of leaving the
  chain for a skip that never comes. `last_bc` is used for nothing else;
  a block compiled again sets it afresh. The generated code is unchanged
  (same kept-file key).
- **Loops found**: PE 0x4c9a0-0x4c9a8 (the RAM-flag wait, 39M turns in a
  6000-frame race), 0x350b8, 0xb9bd8 (the `strlen`: verdict `POLL_FIXED`
  but the pointer moves, so the fixed-point test always fails); BotE
  0x4c6cc, 0x3022c, 0x3f97c; Scud none (`M3_POLL_LOG=1`).
- **Measured**: laptop, 3600 frames `M3_JIT_WAIT=1` (mostly boot and
  attract, race from 2900), alternately: 11.0 / 11.5 / 11.5 s -> 9.75 /
  10.03 / 10.05 s (-12%); block calls 342.5M -> 303.5M, linked 52.4% ->
  69.0% (calls from `Cpu::run` 163M -> 94M); cycles skipped 81.4% ->
  82.5%. Pixel 3 (`ab7.sh`: `hl_pl` against `hl_bs`, both kept code
  `code-v5`, frames 3000-7000 with `--drive 2900`, 90 s rests): 8.78, 8.73
  ms a frame (one run 9.40, slow throughout, boot too) against 8.99, 9.05,
  9.00 (-2.5%); frames 0-3000 13.97 s against 15.88 s (-12%); linked
  70.6% -> 83.4%.
- **Checked**: skip on against off (interpreter, 3000 frames, PC every
  slice + RAM): PE, BotE, Scud exact; laptop `jit_exact.sh 3000` EXACT,
  `M3_REBOOT_AT=1500` 3200 EXACT; Pixel 3 `ex6.sh` EXACT fresh and kept.

### Blocks that run on past a bc not taken: fewer calls, no faster (2026-12-12; ARM64 codegen step 4b; not kept)

- **Tried**: a block went on past a conditional `bc` without link (taken:
  `npc = target; n = idx + 1; goto out`); the block told the dispatcher
  how it left in `ctx.io` (1 a device access, 2 a stop the interpreter
  takes over, 3 a short `bc` back taken, which is all the poll skip needs,
  `bpc = start + 4 (k - 1)`), so `k < len` no longer meant a stop.
  `last_bc` became a count of a block's short loops (cleared only when its
  one loop is never skippable). Exact: `jit_exact` 3000 and across a
  reboot, BotE and Scud JIT against interpreter, `M3_JIT_CHECK` 3000
  frames 0 failed for all three, Windows under Wine the same, Pixel 3
  fresh and kept EXACT.
- **Past every bc** (backward ones too): laptop 3600 frames calls 303.5M
  -> 255.7M (-16%), 5.9 -> 7.1 instructions a call, but 10.3 -> 10.75 s
  (+4%): a loop's block now carries the code after the loop, so every
  turn loads and stores more registers.
- **Past forward bcs only** (backward ones end the block as before):
  laptop calls -12% (267.4M), linked 69.0% -> 64.9%, time the same
  (9.06-9.75 s against 9.17-9.23 s); entries from `Cpu::run` unchanged
  (94M). Pixel 3 race (frames 3000-7000, kept code each, 90 s rests): 8.84
  / 9.54 / 8.77 ms a frame against 9.49 / 8.74 / 8.76 (one slow run each:
  the same); calls -17% (707.7M -> 588.4M); kept file 20.5 -> 33.7 MB.
- **So**: the cost on arriving at a block (TECHNICAL 17 "Block entry on
  ARM64 after steps 1-3") is not the number of calls: a taken exit inside a
  longer block pays the same entry and exit, plus more register loads at
  entry. Not kept (bigger kept file, slower compile, no gain); the patch
  is in the maintainer's notes. Step 4c (loops inside a block) would cut
  calls the same way and is not planned on these numbers.
- **Found on the way**: blocks compiled ahead from `blocks.bin` (and kept
  code) are put in whenever memory matches, whatever the list's shape. A
  list a different block rule made (a branch inside it that the current
  emitter treats as an end) compiled to code that ran on past that branch:
  jit_exact failed with the first variant's cache present. A rule change
  must change `blocks.bin`'s magic ("2DB1") and the kept file's version.

### Scud on ARM64: a NaN's sign differs between the interpreter and translated code (2026-12-12; fixed 2026-12-13)

Found with `M3_JIT_CHECK=1` on the Pixel 3: blocks 0x4f680-0x4f690 of
Scud (`fadds f1,f1,f1; fneg f1,f1; fmadds f12,f12,f1,f15; ...`) left
quiet NaNs `7ff8...` after the interpreter and `fff8...` after the
translated code. The block's inputs (printed on the phone): f1, f15,
f16, f17 all the positive quiet NaN, f12-f14 zero. So `fmadds
f12,f12,f1,f15` has two NaN operands: f1 (negated by the fneg) and f15.

**The cause: which NaN wins was left to the host.** The PowerPC gives
the first NaN operand in the order **A, B, C** (quieted, sign kept; for
fnmadd / fnmsub too, which do not negate a NaN), and when the NaN is
born (inf - inf, 0 x inf, sqrt of a negative) the default NaN
`7ff8000000000000`. Our C `a * c + b` gives whichever operand the host's
add instruction favours, and the compiler is free to swap the add's
operands: clang on ARM64 (the interpreter) put b first, MIR put the
product first. On x86 both picked c, which is also wrong; and x86's own
default NaN is `fff8...`, so every born NaN differed from the 603 on
the PC.

**The fix, for the multiply-adds only** (fmadd, fmsub, fnmadd, fnmsub,
single and double): when the result is NaN it becomes the PowerPC's
(`nan_of` in ppc.cpp for the interpreter; the generated C calls the same
out of line, `{ double h_t = ...; if (h_t != h_t) h_t = c->nan_fn(xo5,
a, b, c); ... }`, `NativeCtx::nan_fn` = `ppc::ppc_nan`, `rs(...)` for the
single forms). After it: laptop `jit_exact` 3000 and across a reboot
EXACT; JIT_CHECK failed 0 for PE, BotE and Scud on the laptop and the
Pixel 3 (Scud had 10 there); Windows under Wine the same as Linux.

What it costs (Pixel 3, PE race frames 3000-7000 with kept code, against
the code before, which runs 35.2-35.3 s from a cool start): every float
arithmetic operation fixed, inline in the generated C (`np1`..`np3`
macros): 37.4 s, +6%, kept file 20.5 -> 23.6 MB; every operation, the
fix out of line: 36.8-36.9 s, +4%, 22.6 MB; the multiply-adds only, out
of line (kept): 35.6 s at best, about +1%, 21.9 MB.

Still left to the host (no check fails on either host): fadd / fsub /
fmul / fdiv with two NaN operands (the compiler may swap a commutative
add's or multiply's operands; nothing seen), and born NaNs outside the
multiply-adds on x86 (`fff8...`, the 603 `7ff8...`; the same in the
interpreter and translated code, so only against a real 603). Neither
is known to change the play. Not handled (both hosts quiet it the same way, so no check fails): `lfs`
of a signalling NaN; the 603 converts it to double without quieting,
the host's float-to-double conversion sets the quiet bit.

### Scud crashed on ARM64: MIR's leaf functions and x18 (2026-12-16; `src/core/recomp/mir-patches/aarch64-leaf-lr.patch`, `aarch64-x18-android.patch`)

- **What was seen**: the Pixel 3's app (v0.1.11) died in every Scud Race
  Plus race after ~3.5 minutes, linked or single: SIGSEGV on the game
  thread with pc = lr = 0x88888888. Daytona ran 382 s without it; the
  laptop (x86-64) never; the ARM64 `cab603_headless` on the phone did the
  same (`--data data/scudplus`, the RACE presses, `--drive 3800`), with or
  without sound, with or without the kept code, at MIR opt 0, 1 and 2 (the
  symptom moved: SIGBUS at a small address at 0 and 1), between frames
  8800 and 8900; `M3_NO_JIT=1` (the interpreter) ran on, and
  `M3_JIT_CHECK=1` flagged nothing before the crash.
- **How found**: a throwaway SIGSEGV handler in headless (a ring of the
  last 16 blocks the dispatcher entered and their native addresses, the
  registers from the ucontext, 8 KB of the last block's machine code to a
  file, disassembled with the NDK's `llvm-objcopy -I binary` +
  `llvm-objdump`). The block at guest 0x53ED0 (Scud's colour routine in
  RAM, from 0x53EA0: four bytes of a word added to four others and each
  compared with 0x100, cr0-cr7 all set, then `blt`s) compiled to a leaf
  function with **no prologue** that put the condition register in **w30**
  (`orr w30, w13, w7`) and ended in `ret`: cr = 0x88888888 (all eight
  compares "less than") became the return address.
- **The bug** (MIR `mir-gen-aarch64.c`, `target_make_prolog_epilog`): x30
  is allocatable (not fixed, and "call used", so not counted among the
  saved registers), and a leaf function that uses no callee-saved register
  and no stack slot gets no prologue, so lr is never saved. Any leaf with
  enough values live to reach x30 returns to garbage, on every ARM64 OS.
  **Fix** (`aarch64-leaf-lr.patch`): a leaf using x30 gets the prologue
  (which stores lr at [sp+8] and the epilogue loads it back).
- **Also, Android's x18**: the registers showed guest data in x18
  (0x88888880). x18 is the platform register; Android keeps its shadow call
  stack there, and MIR reserved it only for Apple. Not this crash (after
  the x18 fix the colour went to x17 and the crash stayed), but code that
  clobbers x18 breaks any platform function on that thread that uses the
  shadow stack. **Fix** (`aarch64-x18-android.patch`): fixed on Android too.
- Both patches' names are in the kept code's key: old `code-android-arm64.bin`
  files are ignored ("not for this build") and made again.
- **Checked**: the phone's headless Scud run to frame 16000 (204% of real
  time), its eight pictures (every 2000 frames) byte-equal to the laptop's
  same run; ctest. Released in v0.1.12 (2026-12-17): the CI-signed app
  installed over 0.1.11 (`adb install -r`, its data kept) ran a scripted
  Scud run of 20000 frames in the window (344 s, 101% of arcade speed, four
  races started), no crash (0.1.11 crashed at ~210 s).

### The run's statistics count from the last power on (2026-12-17; `Cpu::reset`)

- **Seen** while writing the guide's "Try it" runs: a headless race from a
  new save folder printed `213.3% of the instructions run translated`.
- **Cause**: the board powers on again at frame 400 when it makes a new
  EEPROM single (`Model3::single_if_new`), and `Cpu::reset` sets `cycles`
  to 0, while the statistics (`poll_skipped`, `native_insns`, calls,
  links, device accesses, the `interp_*` counts) went on from the first
  power on. Only the summary's percentages were wrong; runs from an
  existing EEPROM (every check and `jit_exact.sh`) never power on again.
- **Fix**: `Cpu::reset` zeroes them too, so the summary covers the span
  since the last power on. The same race then printed 99.5% translated,
  303.5M calls (5.9 instructions each), 69.0% linked, 82.5% of the cycles
  skipped: the numbers of "The poll skip for rotated loops" above.
  `jit_exact.sh 3000` EXACT after it.
- Also seen: with a new save folder headless loads the kept code twice
  (`enable_recompiler` before `single_if_new`'s run and again after
  power on), ~1.3 s each on the laptop; only on that folder's first start.

### 8z. A crash at a second start: the workers' count (2026-12-23; `recomp/jit.cpp`)

"Unhandled division by zero" in Reel603's Windows package under Wine, at its
second start (the first with a kept `blocks.bin`). The address, disassembled in the
stripped program, was `queue.size() / workers.size()` in `Jit::work`: the
constructor fills `workers` as it starts the threads, so the first one could run
before the vector held it and divide by 0. Only with work waiting at once,
so never at a first start; any system, any game. Now `worker_count`, set
before the first thread starts.

## 16. The import (stage 12; `src/core/board/romset_import.*`)

- **What**: the program makes `data/<set>/` from the player's zips itself
  (no Python): a port of `tools/romtool.py` (1b). Chips found by the CRC-32
  in each zip's directory (any zip or file name; split or merged sets;
  folders give their `*.zip`), read and CRC-checked with **miniz** 3.0.2
  (MIT, fetched pinned by SHA-256), laid out by MAME's tables
  (`tools/romsets.json`, built into the program by `tools/embed.cmake`; a
  small ordered JSON reader in the same file). Files go to
  `<set>.part/` and are then moved into `<set>/` one by one, `romset.json`
  last (`roms::made` = it exists): an interrupted import is not taken as
  made, and files of ours already in `<set>/` (logo.png, Scud's pictures)
  stay. `romset.json` is written the way Python's `json.dump(indent=1)`
  writes it.
- **Checked** (2026-12-04): `cab603_headless --import out/imp roms` (roms/:
  dayto2pe, daytona2, scud, scudplus and an unrelated zip) wrote the three
  sets, **all 27 files byte-equal** to romtool.py's (the ROMs and
  `romset.json`), 6.3 s on this laptop.
- **A new EEPROM made SINGLE by the program** (`Model3::single_if_new`,
  2026-12-04): when the EEPROM holds no settings (no `M3SEGA` mark / CRC),
  power on, 400 frames unseen (no sound) while the game writes its defaults
  (LINK ID MASTER), LINK ID SINGLE (record +18 = 0 in both copies, CRC made
  again: `d2ee::set_link_id`), power on again, `frame` back to 0 (scripts
  count from there). **Scud's LINK ID is record +18 too**: a new Scud
  EEPROM after 400 frames and our SINGLE one (`ref/nv-ours/scudplus-single.bin`)
  differ only at record +18 (1 -> 0) and +1 (the write count, 1 -> 2); the
  same holds for PE against MAME's SINGLE NVRAM (COUNTRY Japan in both, the
  defaults). (The EEPROM file stores 16-bit words low byte first: a byte
  diff of the files shows +19 and +0.) Used by the window (first start and a
  game's first switch), `cab603_headless` (an EEPROM without settings, unless
  `M3_NEW_EEPROM=1`) and the scenery packs. **Checked**: empty save
  folders, headless PE to the car select and rolling start, Scud to its
  select and a race; the window (PE) to the rolling start. Not checked: the
  menu's Game switch to a set never played (same helper).
  **That switch was broken** (2026-12-10, the maintainer: Scud Race Plus
  chosen the first time looped its boot screen, "CANCELLED", until LINK ID
  SINGLE was set by hand): `load_nvram` kept the board's EEPROM and backup
  RAM when the save folder had no file, so Scud started with Daytona 2's
  EEPROM, valid by its mark and CRC; `single_if_new` did nothing and Scud
  wrote its defaults, LINK ID MASTER, over it (headless: Daytona's
  `eeprom.bin` in a Scud save folder: record +18 = 1, a black screen).
  Fixed: a missing file means a blank memory (0xFF). The window also puts a
  saved LINK ID other than SINGLE back to SINGLE at every start and game
  switch (`single_again`; linked play sets its own afterwards and never
  saves it), which repairs saves already broken this way.
- **The ROMs screen** (2026-12-04; `FrontEnd::show_roms`, screen ROMS,
  `ui::RomsView` filled by `main.cpp` each frame; `roms::Job`, the import on
  a thread): with no game made (`roms::made`: `romset.json`), `cab603` now sets
  up the window, GPU and front end **before** the board, runs a small loop of
  its own showing ROMS (no way back: Quit), looks in `roms/` at once and
  takes zips from **Choose zips…** (`SDL_ShowOpenFileDialog`, many, its
  answer on another thread under a mutex) or dropped on the window
  (`SDL_EVENT_DROP_FILE`); every set complete in all the paths given and not
  yet made is written (progress on the screen); the first game made starts
  the board as before (controllers found meanwhile are handed on as their
  ADDED events). Per game: Ready / Found / "N chips missing" (only when chips
  of its own were found: PE and BotE share 6) / Not found. The main menu's
  **ROMs** row opens the same screen (looked in again on opening; zips
  dropped on the main menu open it); new games join the Game row.
  **Checked** (a scratch folder with only `roms/dayto2pe.zip`): the screen,
  the import (31% at 0.8 s), the title; then with scud zips added, main
  menu > ROMs found and made Scud (Ready), Back to the ROMs row; an
  ordinary start (`--frames 3600`) unchanged. Dropping (2026-12-04):
  `M3_ROMS_DROP="T:PATH|PATH"` (tests) hands files to the screen as a drop
  does; from an empty folder `dayto2pe.zip` dropped at 2 s was imported
  (`crom.bin` byte-equal with ours) and the game started. Not checked: the
  file dialog (a person), a drop by hand, pads on that screen.
- **The package can be shared** (2026-12-04, `tools/build_ubuntu24.sh`):
  by default `cab603`, `cab603.sh`, `PLAY.txt`, the font licence and an empty
  `roms/` (3.0 MB tar.gz); no `data/`, `cache/` or EEPROM (the launcher no
  longer copies one: `single_if_new`). The script fails if the tar lists
  `data/`, `cache/` or a `.bin`, or if any 64-byte piece of a made set's
  `crom.bin` (every 64 KB, pieces of more than 8 different bytes) is found
  inside `cab603` (the check finds a piece put in on purpose). `--with-data`
  makes the old package (this machine's data and recompiler cache: never
  shared). **Checked**: the package unpacked into an empty folder with only
  `roms/dayto2pe.zip`: the ROMs screen, PE made, the title; started again
  with `--frames 3600` and the race presses: the rolling start (a new
  EEPROM made SINGLE).
- **The menu at scale 0 after the ROMs screen** (fixed 2026-12-04, seen by
  the maintainer on the 780M PC and in our shots): `Canvas::set_logo` sets the
  canvas scale to 0 (a new atlas wanted) until the next `layout()`; with
  the board now loaded after the window, `load_logo` came after the last
  `layout()`. An ordinary start was saved by a resize event re-laying it
  out; after the first start's ROMs screen nothing did, and every position
  (scaled by `s`) collapsed to the top left: the title's name over PRESS ANY
  BUTTON, the menu off the top left. `layout()` now follows `load_logo`.
  Checked: the first start's title and main menu drawn right.
- **780M PC test of the shareable package** (the maintainer, 2026-12-04): zips in
  `roms/` found, every game made; Scud courses in Daytona 2 raced. Their
  report (next tasks, PROGRESS Hand-over): Daytona's select after ours
  does not take the gas (it waits for its timer; the maintainer wants it
  skipped); AI cars flash in and out; no pit lane (the graft's dummy pit
  zone); polygons flicker in the track sometimes.
- **The sharing audit** (2026-12-04, `tools/dev/check_sharing.py`,
  `docs/SHARING.md`): pieces of every made game file (32 bytes every 4 KB,
  73,593 from 24 files of dayto2pe, daytona2, scudplus; fills and counting
  runs skipped) looked for at every offset of the 120 tracked files and
  `build/cab603`, `build/cab603_headless`: none (14 s). Without the counting-run
  filter one piece of Scud's program (0x383000, 16-bit 0x0169, 0x016A, ...)
  matched the four Outfit fonts and `cab603`, which hold the same run.
  Runs of 16+ bytes written as hex in text: the 315-5881 trees (MAME's)
  and CMakeLists' tags and hash, none in the game files.
  `tools/romsets.json` (MAME's ROM list: CRCs, keys) now credited in
  THIRD_PARTY.md.

### The common ROM folders (2026-12-13; `roms::common_folders`)

- **What**: after `roms/` and the zips chosen or dropped, the import also
  looks in the folders other programs keep arcade zips in, last, so the
  player need not copy them into ours (the maintainer's wish: EmuDeck's
  `~/Emulation/roms/model3` on Bazzite). There only zips **named** as a known
  set or its parent are opened (`dayto2pe`, `daytona2`, `scudplus`, `scud`,
  any case): a whole MAME collection (tens of thousands of zips) is not read.
  Chips found earlier win, so `roms/` comes first. The ROMs screen lists the
  folders found under "Also looked in" (home shown as `~`). Not on Android
  (the app sees only its own folder). `cab603_headless --import ROOT` with no
  paths does the same (prints `also (by name): ...`); a missing `roms/` is
  passed over (it said "not a zip: roms" until 2026-12-17). **Run again**
  (2026-12-17, the guide's 13a): a scratch HOME with `Emulation/roms/model3/dayto2pe.zip`
  and `mame/renamed.zip` (Battle on the Edge): PE made, the renamed zip
  not opened (BotE 6/47, the shared chips); the import byte-equal with
  romtool.py again (27 files, 6.3 s); a run killed at ~2 s left only
  `dayto2pe.part/` and the next run made the set.
- **Where** (those that exist): Linux: `~/Emulation/roms/` (EmuDeck) and
  `~/retrodeck/roms/` (RetroDECK), their subfolders named `model3`,
  `supermodel`, `mame` or `arcade` in any case, Model 3's first; the same
  under `/run/media/*/` and `/run/media/*/*/` and `/media/...` (an SD card or
  drive: the Deck's card is `/run/media/mmcblk0p1`); `~/.mame/roms`,
  `~/mame/roms`, MAME's Flatpak `~/.var/app/org.mamedev.MAME/.mame/roms`.
  Windows: `%USERPROFILE%\Emulation\roms\...`, `%USERPROFILE%\mame\roms`,
  and on every fixed or removable drive `X:\Emulation\roms\...` (EmuDeck
  for Windows), `X:\RetroBat\roms\...`, `X:\MAME\roms`
  (`SetErrorMode` so an empty card reader asks nothing). The folder names
  are what these programs are known to use; the Windows ones are a guess
  not checked on a real EmuDeck or RetroBat install.
- **Checked** (2026-12-13): a scratch HOME with `Emulation/roms/Model3/dayto2pe.zip`
  and `Emulation/roms/mame/{scud,scudplus,renamed,junk}.zip`: dayto2pe and
  scudplus made, the renamed and junk zips not opened; under Wine a
  `C:\Emulation\roms\Model3\dayto2pe.zip` was found and made; the ROMs
  screen's rows seen in the window.

### One preparing step (2026-12-08; `src/core/ui/prepare.*`)

- **What**: what the window makes from the ROMs after the import is made in
  one go on the **PREPARE** screen ("Preparing your games"), not at
  scattered moments. `ui::Preparer` holds the jobs, each on a thread of its own:
  - each made game's **logo** (`run_to_logo`; Daytona 2's still captured on
    the window's renderer: `take_logo` in `main.cpp`, then
    `logo_written`). `make_logo_later` is gone;
  - **the dome** when its pack is not of this version
    (`make_dome_pack`, then loaded). `main.cpp`'s own thread only loads a
    current pack;
  - **Scud's courses** (pictures and the five packs, the packs on
    `SceneryPacks`' makers) only when the Courses option is on.
  
  The dome and Scud's are Cab603's, registered with the Preparer since
  step 5b of the core split (`src/games/cab_prepare.*`; below in 18).
  `add()` gives a job for each thing missing, once per run.
- **When the screen shows**: after the first import (in the ROMs loop,
  before the board exists); at start-up when anything is missing (a pack
  version change, deleted files: the board held, `board_hold`, while it is
  shown); after the main menu's ROMs page makes new games; after the
  Courses pop-up's OK. It leaves by itself when all have ended, or on
  **Continue in the background** / Back. The main menu then shows "Preparing
  in the background: N of M made". The on-demand paths stay as fallbacks
  (the name in type, PE's BEGINNER scenery, the course select's wait).
- **The Courses pop-up** (`FrontEnd::update_ask` / `draw_ask`): turning
  Courses to Scud Race while `Preparer::missing(cab::SCUD_COURSES)` (pictures or any
  pack not current) asks first, with the minutes (75 s a pack, by rounds of
  makers) and ~150 MB. OK sets the option, `Ask::ScudAccept` (a `Request::Game`; was `Request::ScudAccept`), then
  PREPARE; Cancel leaves the option off. Already on from before: made at
  start-up, no pop-up.
- **Packs made side by side**: `SceneryPacks::makers()` threads (hardware
  threads / 4, 1-3; `M3_PACK_MAKERS=N` for tests). The wanted pack is
  still taken first; a pack being made is skipped by the others.
- **The recompiler's cache** is written through a temporary file of its
  own (`blocks.bin.tmpN`). Boards of one game (the window's, logo and pack
  makers) end side by side and had shared one `.tmp` name.
- **Checked** (window, 960x540, unthrottled, scratch folders):
  - a first start with dayto2pe and daytona2 zips: import, PREPARE (logo
    and dome), on by itself to the title with the logo (~45 s with the
    board held);
  - logo and dome deleted: PREPARE at start-up, Continue at 5 s, the
    menu's "0 of 2 made", the logo appearing at ~70 s;
  - Courses: the pop-up, Cancel (still Daytona USA 2), OK: PREPARE with
    the five packs; course 0's pack **byte-identical** to the one made
    before;
  - the repo's own `cache/daytona2/dome.bin` was of an older version and
    was remade, as it should be.

### The Windows build (stage 12, begun 2026-12-04)

Cross-compiled on Linux with MinGW-w64, tried under Wine (plan: PROGRESS
stage 12). What differs between the systems lives in `src/core/platform/`:
- `sock.h`: the link's sockets (`src/net/link.cpp`) through `plat::sock_*`:
  POSIX on Linux, Winsock on Windows (`WSAStartup` once on the first socket,
  `closesocket`, `ioctlsocket` for non-blocking connects, `WSAPoll`,
  `WSAGetLastError` with `FormatMessage` text, char-pointer buffers). A
  socket stays an `int` (Winsock's values fit; `INVALID_SOCKET` -> -1).
  On Windows `SO_REUSEADDR` would let a second program take a TCP port in
  use, so the host's listening port does without it there (the UDP beacon
  keeps it: a host and a joiner on one PC).
- `fs.h`: `plat::make_dir` (`mkdir(p, 0755)` / `_mkdir`). MinGW has
  `dirent.h`, `stat`, `rmdir`, `usleep`, `getpid`, so the rest builds as
  is. Non-ASCII paths: the programs' manifest sets the UTF-8 code page.
- The JIT threads' lower priority: `SetThreadPriority(BELOW_NORMAL)` on
  Windows (`setpriority` on Linux).
Linux unchanged: a two-cabinet headless link (`--link host` / `auto`) to
the rolling start, /02 on both, after the change.

The build (`tools/build_windows.sh [--package]`, toolchain file
`tools/windows/mingw64.cmake`, into `build-win/`):
- SDL3 fetched and built static (`D2_FETCH_SDL`); `-static` so the .exe
  needs no MinGW DLLs; `NOMINMAX`, `WIN32_LEAN_AND_MEAN`, `_USE_MATH_DEFINES`.
- Vulkan: nothing linked (since 2026-12-20): volk opens `vulkan-1.dll`
  (the loader every GPU driver installs) at start and loads every function
  (TECHNICAL 17 "Vulkan through loaded pointers"). No Vulkan SDK, no import
  library (until then one was made by `dlltool` from the headers).
- `m68kmake` (run while building) is made with this machine's C compiler
  when cross-compiling.
- MIR builds with its own `_WIN32` code (VirtualAlloc, the Win64 calling
  convention); no `m dl` there.
- `cab603.exe` is a GUI program (`WIN32_EXECUTABLE`, `SDL_main.h` gives
  WinMain); a manifest (`tools/windows/app.manifest`) sets the UTF-8 code
  page (non-ASCII folder names through the narrow file calls),
  per-monitor DPI and Windows 10+.
- `--package`: `dist/Cab603-win64/` (`Cab603.exe` stripped, roms/,
  `PLAY.txt` from `tools/package/PLAY-windows.txt`, the font licence) and a
  .zip; refuses `.bin` / data / cache, and pieces of any made program ROM
  inside the exe.
Checks (`tools/dev/win_check.sh`, needs Wine): the import from roms/
byte-equal with Linux's `data/`; a BEGINNER race to 3600, interpreted
(`M3_NO_JIT=1`) and recompiled (`M3_JIT_WAIT=1 M3_NO_JIT_CACHE=1`), its
shots every 600 frames and EEPROM byte-equal with the Linux build's (the
board repeats frame for frame, so any difference is the port); the window
under Wine (a menu and a race picture).

**First build and checks (2026-12-04, mingw-w64-gcc, Wine on Arch):**
- Compile fixes: `localtime_r` -> `localtime_s` (the RTC, `devices.h`);
  `setenv` / `unsetenv` -> `plat::set_env` / `unset_env`
  (`src/core/platform/env.h`, `_putenv_s`; headless `--variants`).
- **The JIT cache was never saved on Windows**: `rename()` there fails
  when the target exists, leaving `blocks.bin.tmp`. Now
  `plat::replace_file` (`src/core/platform/fs.cpp`: `MoveFileExA(...,
  MOVEFILE_REPLACE_EXISTING)`; POSIX `rename`) for the cache, the dome /
  scenery packs (`dome.cpp`) and the import's moves. `windows.h` is kept
  in that .cpp: its `near` / `far` macros break other files. Seen: the
  cache's time changes after a Wine run.
- **`getenv` per polygon** (`M3_SKIP_TEX` in the scene walk; per instance
  in the smoothing; per scan line in the tile layers): Wine's C runtime
  is slow at it; the 3D scene under Wine took 90 s of 3600 frames (Linux
  13.5 s). Read once now: Wine 90 -> 6.5 s, Linux 13.5 -> 9.5 s (the
  window, 3600 frames, 960x540 unthrottled; GPU pictures byte-equal before
  and after).
- `win_check.sh`: import (24 files, three sets), the interpreted race and
  the recompiled race (shots and EEPROM): **all byte-equal with Linux**.
  The `--gpu` race (6 shots, 3D drawn): byte-equal too. A picture's GPU
  cost is alike (17.5 vs 18.5 ms at 1080p from a snapshot); the board alike
  (interpreter 30 vs 31 s).
- The window under Wine: Vulkan on the HD 620, the menu and a race
  picture right, 207% of arcade speed unthrottled. Only ~1 picture a
  second is shown there, but the Linux build through X11
  (`SDL_VIDEO_DRIVER=x11`) does the same: XWayland's presenting on this
  GNOME, not the port.
- Wine: a new prefix's `wineboot` waits for ever on the Mono / Gecko
  install prompt; `win_check.sh` sets `WINEDLLOVERRIDES="mscoree,mshtml="`.
- **Linked play, Linux with Windows** (headless, one laptop): a Linux host
  and a Wine joiner (`--link auto`: Winsock heard the beacon), then a
  Wine host and a Linux joiner (`--link 127.0.0.1`: Winsock's listening
  socket), the race presses to 4300: one BEGINNER race, POSITION /02 on
  both, 105-109% of real time; frame 4200's pictures **byte-equal between
  the two runs** (which system hosts does not matter). Two windows (the
  lobby screens) not tried across the systems: they use the same sockets.
- **The package** (`--package`, 2.9 MB zip): unpacked into an empty folder
  with only `roms/dayto2pe.zip`, `wine Cab603.exe`: the ROMs found and
  made (`crom.bin` byte-equal), the title at 20 s; `data/`, `cache/`,
  `save/` made beside the exe (so PLAY.txt says: not Program Files; and
  SmartScreen's warning, the exe being unsigned). `check_sharing.py` now
  also looks inside `build-win/*.exe` when built: nothing found.
- `cab603.exe` is a GUI program: started from a command prompt it attaches to
  it (`plat::attach_parent_console`, `src/core/platform/console.*`) so `--help`
  and the logs show; under Wine output goes to a pipe anyway (not tried
  on real Windows).

### The test app: CI's Windows and Android builds (2026-12-21; `tests/app/`)

core603's CI (`.github/workflows/test.yml`) had a Linux job only: the
libraries and `core603_tests`, without SDL. The window, the Windows
package and the APK were built only by a game's CI (Cab603's
`release.yml`), so a core change that broke them was found there, late.
Now `tests/app/` holds `core603_demo`: a game with every `app::GameModule`
hook empty (`demo_module.h`), no set in its table (`romsets()` is
`{"sets": {}}`), one menu game `demo` that is never made, so the window
stays on its ROMs screen and the headless tool stops at "data/demo/romset.json
missing" (exit 1). It has its own `core603.conf` (NAME Core603Demo, PROGRAM
`core603_demo`, HEADLESS `core603_demo_headless`, ANDROID_DIR `android`,
SETS empty) and CMakeLists (the core by `add_subdirectory(../..)`,
`CORE603_TESTS` off), so CI runs the very scripts a game runs, from that
folder:

- **windows**: MinGW-w64 (posix threads) `../../tools/build_windows.sh
  --package`, then `wine build-win/core603_demo_headless.exe --version`
  must print "core603 demo" (a missing DLL or a crash at start fails it).
- **android**: JDK 17 and the NDK `tools/build_android.sh` pins (sdkmanager),
  `build_android.sh --app` (libmain.so, the APK from `android/` filled by
  `tests/app/android/`: `org.core603.demo.DemoActivity`, a plain icon) and
  `build_android.sh` (the headless tool for ARM64).

Locally (this laptop): the Linux window shows the ROMs screen; Windows
build + package 3 min 20 s, `--version` under Wine; the APK built.

**What the demo found**: the core's ROMs screen and usage still named
Cab603's zips (`dayto2pe.zip; daytona2.zip; scudplus.zip with scud.zip`),
its Android folder (`Android/data/org.cab603.app/files/`), the main
menu's ROMs line (Battle on the Edge, Scud Race Plus) and the programs
(`cab603`, `cab603_headless`). They are now `ui::ProgramText` fields the
game fills: `program`, `headless`, `roms_help`, `zips`, `zip_names` (empty:
the "for zips named ..." sentence left out), `app_id`; the core's
defaults are generic. Cab603's `cab::Module::program_text` sets its old
words, so its screens read as before (checked: the first start's ROMs
screen, `--help`, the headless usage).

## 17. Android (on `main` since 2026-12-13; plan: `docs/ANDROID.md`)

### Setup: the tools on the development machine (phase 0)

- The Android SDK (command-line tools, `platform-tools` for `adb`) in the
  usual SDK folder (`$ANDROID_HOME`, by default `~/Android/Sdk`).
- The NDK, r27 or later. Installed with the SDK's own manager, run under a
  JDK 17 (`JAVA_HOME` pointing at it; newer JDKs are not supported by the
  SDK tools):
  `sdkmanager --install "ndk;30.0.16248370" "platforms;android-32"`
  (r30, the current stable one on 2026-12-11; `android-32` is Android 12L,
  the test phone's). Older NDKs side by side are ignored: the build script
  names the version.
- The NDK's compiler for the phone is
  `<ndk>/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android31-clang++`
  (target ARM64, API level 31): checked to make an `aarch64` PIE executable.
- JDK 17 is needed again in phase 3 (Gradle, the app).
- `glslc` as for the PC build.

### Setup: the phone

- Settings > About phone > tap Build number 7 times; Developer options >
  USB debugging on; plug in over USB and accept the computer's key
  ("Always allow").
- Check: `adb devices` lists it; `adb shell getprop ro.build.version.sdk`
  answers (31 or 32 for Android 12 / 12L).
- Charging over the laptop's USB is enough; the wall fast charger during
  speed runs heats the phone and makes it slow down sooner.
- The test phone (Pixel 3, CalyxOS) answered API **34** (Android 14), ABI
  `arm64-v8a`, 3.6 GB of memory (2026-12-11).

### Phase 1: the build for the phone (`tools/build_android.sh`)

- `tools/build_android.sh` configures CMake with the NDK's toolchain file
  (`arm64-v8a`) into `build-android/` and builds only `cab603_headless`.
  The CMake option `D2_HEADLESS_ONLY=ON` skips SDL and the window program.
- The minimum API level is **31** (Android 12). At phase 1 it was 33,
  because the renderer called Vulkan 1.3's `vkCmdBeginRendering` /
  `vkCmdEndRendering` directly and the NDK's `libvulkan.so` stub has those
  names only from API 33; since phase 2 they are looked up with
  `vkGetDeviceProcAddr` (only on a 1.3 GPU), so 31 links.
- Bionic built everything else as it is: `mallinfo2` (memory lines) was
  already only for glibc, so on Android the heap figures print -1.
- To run it: `adb push build-android/cab603_headless data/dayto2pe
  /data/local/tmp/cab603/` (the import's output from this machine: it never
  leaves the PC and the phone), a SINGLE EEPROM beside it, then from
  `adb shell` in that folder as on the PC (`data/…`, `cache/…` relative).
  Results pulled back with `adb pull` and compared with `cmp` on the PC.

### Phase 1: the board is exact on ARM64 (2026-12-11)

All on the Pixel 3, against the same runs on the laptop:
1. Interpreter (`M3_NO_JIT=1`), 3000 frames, the check-exact skill's presses:
   PC file and RAM dump **equal to the laptop's** byte for byte. So none of
   float rounding, shifts or `char` signedness differs (`-ffp-contract=off`
   holds on clang for ARM64 too). Phone 41.6 s, laptop 26.6 s.
2. Recompiler block by block (`M3_JIT_CHECK=1 M3_NO_JIT_CACHE=1`, 600 frames):
   8565 blocks checked, **0 failed**. MIR's ARM64 code generator needs no change.
3. Recompiler whole runs (`jit_exact.sh`'s presses, 3000 frames; and across a
   power on, `M3_REBOOT_AT=1500`, 3200 frames): PC file and RAM **equal** to
   the interpreter's.
- On the phone c2mir prints `warning -- number N is out of range` for plain
  constants (`0`, `4u`, …) while compiling blocks; never on the PC. Harmless:
  c2mir reads `errno` after `strtoull`, but allocating the number's node in
  between can leave `errno` set under Bionic; the value is already parsed and
  used (the checks above pass). Noise on stderr only.
- After a power on (`M3_REBOOT_AT`) the summary printed "0.0% translated" and
  "poll loops skipped 147.7%" in 2026-12-11's runs (the same on the PC: the
  counters' bookkeeping across the power on). No longer: on 2026-12-17 the
  phone's 3200-frame run across a power on printed 99.5% and 81.4%.
- Run again on 2026-12-17 for the guide (14a), the same three checks on the
  Pixel 3 (API 34): interpreter 3000 frames equal to the laptop's (phone
  39.8 s, laptop 23.5 s); 8644 blocks checked, 0 failed; whole runs of 3000
  and 3200 (power on at 1500) equal. c2mir's "out of range" warning still
  shows (15 and 38 lines).

### Phase 1: speed on the Pixel 3 (2026-12-11)

A BEGINNER race (`--press 1300:coin,1400:start,1500-1560:start,2200-2260:start,2900-…:gas`),
10800 frames, the recompiler, warm block cache, read from the `--mem-every`
lines (which now carry `t`, seconds since the start); 600 frames are ~10.4 s
of game time:
- Without sound: ~8.4 s per 600 race frames, **~124% of real time**
  (the laptop: ~268%).
- With the sound board emulated (it runs on the game thread, in the window
  too): ~22 s per 1200 frames, **~95%**. Pinned to the four fast cores
  (`taskset f0`): the same, so Android's scheduler already keeps the game on
  them.
- The ahead compile of the warm cache (~15.9k blocks; `M3_JIT_WAIT=1`): ~35 s
  with the 3 worker threads (the laptop, 1 worker: ~77 s). A cold start
  compiles as it goes (4808 blocks took 83 s of compile time in 600 frames).
- Memory: ~450-460 MB resident in a race (up to ~940 MB briefly while the
  cache compiles); the phone has 3.6 GB.
- Not measured: a long hot run for throttling (phone temperatures are not
  readable from `adb shell` without root; `dumpsys thermalservice` did not
  update). For phase 5.
- Run again on 2026-12-17 (guide 14a; 6600 frames, warm cache): with sound
  5.9 s per 600 race frames cold (~176%), 7.7 s warm after other runs
  (~135%); without sound 5.6-5.7 s (~182%). The sound has its own thread
  since (Phase 5 / Full speed, stage 1), so it costs the game thread
  little; the phone's warmth decides the rest. 220-270 MB resident.

### Phase 1: the Pixel 3's Vulkan is 1.1

`pm list features` gives `vulkan.version=4198400` (1.1); `cmd gpu vkjson`:
Adreno 630, device API 1.1.128, no `VK_KHR_dynamic_rendering`, no
`VK_KHR_synchronization2` (`VK_KHR_create_renderpass2` is there). Our renderer
required 1.3 at phase 1 (`vk_renderer.cpp` skipped older devices). The
maintainer chose a Vulkan 1.1 path (below).

### Phase 2: the Vulkan 1.1 path (2026-12-11; `src/core/video/vk_passes.cpp`)

- A GPU below 1.3 is taken (1.1 at least); among GPUs of one kind a 1.3 one
  is preferred. Below 1.3 (or with `M3_VK11=1`, for testing on the PC) the
  renderer draws with **render passes and framebuffers** in place of
  dynamic rendering; the start line says `(Vulkan 1.1: render passes)`.
- How: the drawing code still fills `VkRenderingInfo` /
  `VkPipelineRenderingCreateInfo` and calls `begin_rendering` /
  `end_rendering` / `pipeline_target`. On the 1.1 path those make (and keep)
  a render pass for the attachments' formats, sample count, load / store
  ops and layouts, and a framebuffer for the views (dropped in
  `destroy_targets`). Pipelines get a render pass of the same formats and
  samples (compatible: load ops and layouts do not count); a multisampled
  one has resolve targets, as every multisampled pass of ours does.
- Each attachment keeps one layout from start to end of a render pass (its
  initial = final layout): the barriers round the passes do the
  transitions, as with dynamic rendering, and also order the passes'
  loads and stores (no subpass dependencies needed).
- The depth layout is now `DEPTH_STENCIL_ATTACHMENT_OPTIMAL` on both paths
  (`DEPTH_ATTACHMENT_OPTIMAL` is Vulkan 1.2); the 1.3 features
  (dynamic rendering, synchronization2) are asked for only on the 1.3
  path. Synchronization2 was never used (classic barriers throughout).
- Shaders are built for `vulkan1.1` (SPIR-V 1.3) for both paths; nothing in
  them needed newer.
- Checked: on the laptop (HD 620) a BEGINNER race at 992x768 with 4x MSAA
  and bloom, frames 600-4200 every 600: the 1.1 path's pictures are
  **identical** to the 1.3 path's (0 pixels differ); with MSAA off and with
  bloom off it runs without errors; the window's menu (its background's
  own pass) draws the same (only the animation's moment differs). No
  Vulkan validation layer is installed on this machine: not run under it.
- On the Pixel 3 (Adreno 630): the same race's pictures match the laptop's
  apart from GPU rounding: about 0.1-0.2% of the pixels differ, as thin
  lines along the HUD's texel edges (nearest sampling at exactly 2x lands
  on texel borders, rounded differently) and single pixels in the 3D.
- That race ended at pc `2b7c` on the phone and `2b78` on the laptop: with
  the whole cache compiled first (`M3_JIT_WAIT=1`) both end at `2b7c`. The
  last instruction's place within the idle loop depends on which blocks
  were ready yet (warm caches of 17.6k and 14.8k blocks); the pictures were
  the same.

### Phase 2: the Pixel 3's frame time (2026-12-11)

Measured with `M3_DRAW_REPEAT=N M3_DRAW_NO_READ=1` on a race frame
(`--from-3d`, BEGINNER at frame 4200, widescreen): N pictures drawn one after
another, read back once; the line also gives the CPU's part of `draw()`.
The phone's figures vary by 20-30% from run to run (its GPU clock); in ms:

| Size | 4x MSAA + bloom | MSAA off, bloom on | MSAA off, bloom off |
|---|---|---|---|
| 2160x1080 | 126-132 | 66-72 | 56-62 |
| 1920x1080 | 118 | 59 | 51 |
| 1280x720 | 64 | 34 | 29-36 |
| 960x540 | 45-52 | 25-29 | 21-32 |
| 248x192 | | | 13 |

- The CPU's part is ~3 ms at every size: the phone is **GPU-bound**, mostly
  on pixels, with a floor of ~10 ms at a tiny size (vertex work).
- At 1080p with MSAA and bloom off, the arcade's texture filter
  (`M3_TEX_FILTER=0`) saves ~25% (51 to 37 ms); the arcade's lighting
  (`M3_LIGHTING=0`) saves nothing measurable.
- Bloom with 4x MSAA costs far more than either alone (2160x1080: +60 ms),
  likely the tiler's on-chip memory: two multisampled colour targets and
  depth make many more bins (a guess, not measured).
- The laptop for comparison (HD 620, same frame): 1920x1080 full 26 ms,
  plain 17 ms; 960x540 full 10 ms, plain 7 ms.
- So on the Pixel 3 ~30 pictures a second at 720p plain at best; the game
  runs on its own thread at full speed, the pictures drop. Phase 3 needs a
  render scale and phone defaults (see `docs/ANDROID.md` phase 2).
- Again on 2026-12-17 (guide 14a, the same frame, `M3_DRAW_REPEAT=20`):
  2160x1080 124 / 71 / 62 ms, 1280x720 67 / 38 / 34, 960x540 48 / 28 / -
  (full / bloom only / plain), the GPU's figures as before; the CPU's part
  is now ~7-9 ms (was ~3 ms; not looked into: a guess is the renderer's
  work added since, as light and translucency layers). 1080p plain 56 ms,
  42 with `M3_TEX_FILTER=0`. Laptop: 1920x1080 28 / 17 ms, 960x540 11 / 7.
- **Two clock levels**: 960x540 plain took 59-60 ms every time (bloom on:
  28 ms), with `M3_LOG_GPU_TIME=1` the GPU's own time 45 ms against 19.5,
  and the CPU's part 12 against 7.5 ms. Not the renderer: the phone's clocks
  settle at one of two levels per run, by size at random (1024x576 plain
  fast, 864x486 with bloom slow). Check a figure against nearby sizes.

### The Vulkan validation layer's findings (2026-12-11)

Run with `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation` (Arch package
`vulkan-validation-layers`) on the laptop: headless `--gpu` and the window,
a race on both the 1.3 path and the 1.1 path (`M3_VK11=1`).
- **Fixed, the window**: one "render finished" semaphore was signalled every
  frame while the swapchain could still hold it from the last present
  (`VUID-vkQueueSubmit-pSignalSemaphores-00067`). Now one per swapchain image
  (`sem_done[idx]`, made with the swapchain); `sem_acquire` stays single,
  as the frame's fence is waited before the next acquire.
- **Fixed, headless**: the device enabled `VK_KHR_swapchain` without the
  instance having `VK_KHR_surface` (`VUID-vkCreateDevice-...-01387`). Now only
  when the instance was made with a surface extension (`want_swapchain`).
- **Left**: `layer.frag` writes its glow output (location 1) also in passes
  with one colour attachment (`ShaderOutputNotConsumed`, a warning): the
  spec discards such writes; not worth a second shader.
- `M3_VK11=0` used to turn the 1.1 path on (only "set" was checked); now
  `0` means off.
After the fixes: no errors on either path, window or headless.

### Phase 3: the app (2026-12-11; `android/`, `tools/build_android.sh --app`)

- **The build**: our CMake builds `cab603` as `libmain.so` on Android
  (`add_library SHARED`, `OUTPUT_NAME main`; SDL 3.2.26 fetched and static
  inside, `c++_static`), in `build-android-app/`; the script strips it with
  the NDK's `llvm-strip` (41 MB -> 6 MB) into `build-android-app/jniLibs/`,
  then runs Gradle on `android/` with **SDL's own Gradle wrapper and Java
  files from the fetched SDL source** (`-Pcore603.sdlJava`, `-Pcore603.jniLibs`,
  `-Pcore603.buildDir`: nothing of SDL in git, always the same version as the
  library), and the game's part `-Pgame.dir=src/games/android` (since core
  split step 8 `android/` is the core's template, Cab603's TECHNICAL 18 "step 8"). Gradle runs no native build. JDK 17 (`JAVA17_HOME`, default
  `/usr/lib/jvm/java-17-openjdk`); the first run downloads Gradle 8.12 and
  the Android Gradle plugin 8.7.3. compileSdk 33 (installed), minSdk 31.
  The manifest's `grammaticalGender` config change needs compileSdk 34: left out.
  The old debug APK is deleted first (Gradle updates it in place, keeping
  the old library's bytes as a hole: 41 MB instead of 6).
- **The app**: id `org.cab603.app`; `Cab603Activity` (Cab603's, in
  `src/games/android/java/`) extends the core's `org.core603.GameActivity`,
  which extends `SDLActivity`,
  loads only `main`, and takes the program's options from the launch
  (`adb shell am start -n org.cab603.app/.Cab603Activity --es args "'--frames
  3700 --press ...'"`: tests, as on the PC). Debug-signed (sideloaded).
- **Start-up** (`main.cpp`, `__ANDROID__`): `chdir` to
  `SDL_GetAndroidExternalStoragePath()` (`/sdcard/Android/data/org.cab603.app/files`,
  which `adb push` reaches), `roms/ data/ save/ cache/` made, stdout and
  stderr to `log.txt` there. `SDL_HINT_ORIENTATIONS` = landscape both ways:
  without it SDL asks for orientation 13 (any) for a resizable window,
  overriding the manifest. Android's back key is taken as Escape.
- **The window may not be there**: started with the phone locked, Android
  takes the surface away at once and `SDL_Vulkan_CreateSurface` crashed in
  the driver (a null `ANativeWindow`). The first surface now waits for SDL's
  window property `SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER`; SDL sets it again
  when the surface comes back but never clears it when it goes, so an event
  watch also keeps `in_background` (WILL_ENTER_BACKGROUND ..
  DID_ENTER_FOREGROUND).
  Started by `am start` with the phone locked, it still crashed in
  `Android_Vulkan_CreateSurface` (2026-12-12); fixed 2026-12-13 by making
  the surface from a window reference of our own ("Started with the phone
  locked" below).
- **Leaving the app**: `VK_ERROR_SURFACE_LOST_KHR` (from the surface's
  capabilities, acquire or present) marks the surface lost; `present()` then
  asks `VkRenderer::remake_surface` (SDL again) each picture until there is a
  window, and makes the swapchain anew. Checked: HOME, then back: the picture
  returns. (The note here said leaving opens the pause menu in a race: it
  did not, as SDL 3.2 never queues the app's life events; phase 5 below.)
- **The swapchain on a phone held sideways**: not pre-rotated (preTransform
  IDENTITY, the compositor turns it). The Pixel 3 gives the surface's size
  already sideways (2160x1080, transform 90): used as it is. Present then
  answers `VK_SUBOPTIMAL_KHR` every time; that is not taken as a reason to
  remake the swapchain when we chose not to pre-rotate (`sc_turned`).
- **Render scale**: `render_height` (settings.ini; the Display menu's
  "Resolution": Full, 1080, 720, 540, and 384 and 240 for the CRT look, 5p): the picture drawn that many lines high
  and scaled up by the present's blit; the menus are laid out at that size
  too, pointer positions scaled (`ui_k`). Phone defaults (`Settings()` on
  Android): 720 lines, no MSAA, no bloom, the arcade's texture filter.
  Checked on the PC: a 1280x720 window with 540 draws 960x540.
- **On the Pixel 3** (debug APK, scripted race, `log.txt`): first run 82.6%
  of arcade speed (the code cache being made), second 88.2% (the board
  13-14 ms a frame in the menus, ~20 ms late in the race); the pictures
  ~20 a second at 720 lines (renderer 35-40 ms a picture). SDL: "Low latency
  audio enabled" (AAudio). The screen is kept on (`KEEP_SCREEN_ON`, SDL's
  default).
- **MIR's "number ... is out of range" warnings** in the app's log while
  translating: its C front end sets `errno = 0`, parses the number, and
  reads `errno` after work that allocates; on Android something in between
  sets it. Only a warning; the number is used as parsed (the board was exact
  on ARM64 in phase 1). Harmless; not silenced.

### Phase 4: the zips and the menus (2026-12-11; `src/main.cpp` `ZipCopy`, `src/core/ui/frontend.cpp`)

- **Zips from the phone's files**: the ROMs screen's "Choose zips…" calls
  `SDL_ShowOpenFileDialog` as on the PC; SDL 3.2 makes it Android's
  `ACTION_OPEN_DOCUMENT` (the "zip" filter becomes the MIME type
  `application/zip`: other files are greyed; several may be picked) and
  answers with `content://` addresses (from Downloads:
  `content://com.android.providers.downloads.documents/document/raw%3A%2Fstorage%2Femulated%2F0%2FDownload%2Fdayto2pe.zip`).
  Our importer reads plain files only, but `SDL_IOFromFile` opens
  `content://`: `ZipCopy` (main.cpp) copies each on a thread of its own in
  1 MB blocks to `roms/picked-<name>.zip` (`.part` first, then
  `plat::replace_file`; the name from the address's last part, decoded, when
  it ends in `.zip`, else a number). The ROMs screen shows "Copying the zips
  from the phone… N MB" meanwhile; when done the import looks in `roms/`
  again (after the one running, if any: `roms_again`). Sets are known by
  their chips' CRCs, so the copy's name does not matter.
- **The copies removed** (Android only): when an import finishes and no
  game is left waiting for another zip (a set not made with some of its own
  chips found but not all: scudplus without scud.zip), every `roms/picked-*`
  is removed, this run's and earlier ones'. Zips the player put in `roms/`
  (adb, USB) are never removed.
- **Checked on the Pixel 3** (the app cleared with `pm clear`, the zip in
  the phone's Download folder, the app driven by `input keyevent` and `tap`):
  the ROMs screen, Enter on "Choose zips…", the picker (Downloads: only the
  zip selectable), the copy (89 MB, a few seconds), the import, the copy
  removed, PREPARE (the logo, ~45 s), the title, the main menu, Settings,
  Back, Play, coin (5) and start (1): the game's course select.
- **The picker's address need not name the file** (2026-12-17): picked
  from Downloads again, the address was
  `content://com.android.providers.downloads.documents/document/msf%3A1000000456`
  (a media store id, not the `raw:` path of 2026-12-11), so the copy was
  `roms/picked-1.zip`; the import knew the set by its CRCs as meant
  ("Nothing new in these zips", the copy removed). The picker opens on
  Downloads with only the zip selectable; one tap picks it and returns.
- The menus' key line still reads "ESC BACK" on the phone (Android's Back
  is Escape); a small open item.
- **Rows for the phone** (`#ifdef __ANDROID__` in `items()`): no
  Fullscreen; Quit "Close the app."; Play's help names the pad's Back and
  Start; Widescreen's and the Controls page's Back help without F9 / F11;
  "on this phone" for "on this computer"; the ROMs page names the app's
  folder (`Android/data/org.cab603.app/files/roms/`).
- **The pad in the menus**: the main loop already took the D-pad, the left
  stick, A / B, L1 / R1 and Android's Back (as Escape); the first start's own
  loop (the ROMs screen with no game made yet) now takes the left stick
  up / down too (a step each time it is pushed out, past 18000 of 32767).
  Touch reaches the menus as mouse clicks (SDL's default). Link play's
  address row opens Android's on-screen keyboard (`SDL_StartTextInput`); the
  races heard need no typing. Not checked with a real pad on the phone.
- **The state dump on a pad**: both sticks pressed in (L3 and R3) held 1 s
  (`DUMP_HOLD_S`), on every platform (9b3). Not Back + Start: Start held
  opens the pause menu. Neither stick button is bound by default. The note
  "State dump: <folder>" shows in the top right corner for 4 s once the
  dump's picture is taken (a phone has no window title; not in the picture).
  On the phone: `adb pull /sdcard/Android/data/org.cab603.app/files/save/dumps`.
  Checked on Linux with a uinput pad shaped like an Xbox 360 pad (L3 + R3
  held 2 s: one dump, every file written).

### Phase 5: the app away (2026-12-11; `src/main.cpp` `away_hold`, `came_back`)

- **What happened before**: when the app is left (HOME, screen off, a call), SDL
  blocks the main thread inside the event pump until it is back
  (`SDL_HINT_ANDROID_BLOCK_ON_PAUSE`, on by default) and pauses the audio device,
  but our game thread ran on: the attract at full speed behind the menu, a race
  on with nobody playing. The EEPROM was saved only at the end and at a game
  switch, while Android may end an app that is away without any quit event.
- **SDL 3.2 never queues the app's life events** (`SDL_SendAppEvent`:
  `TERMINATING`, `LOW_MEMORY`, `WILL/DID_ENTER_BACKGROUND/FOREGROUND` go only to
  event watches, "handled in this call stack"). A `case` for them in the
  event loop never runs: the old pause-on-leaving never worked.
- **Now**: the event watch sets `in_background` and `away_hold` on
  `WILL_ENTER_BACKGROUND`, clears `in_background` and sets `came_back` on
  `DID_ENTER_FOREGROUND`. The game thread holds while either of the first two is
  set, ahead of the pause menu's own hold (as PREPARE's `board_hold` does, the
  game clock kept from jumping), and on the first held frame saves the EEPROM (not in a
  linked session, whose EEPROM is the link's) and logs `app away: board held,
  EEPROM saved` (flushed: the log survives a kill). The main loop, at the top of
  each pass, takes `came_back`: in a race it opens the pause menu, clears the
  audio stream, then clears `away_hold` and logs `app back`. So the board
  stays held until the pause menu is up. A linked race (`link_phase 2`) is not
  held: the others are in lock-step with us. Nothing is queued for the sound
  while away. `settings.ini` needed nothing: it is saved on every change.
- **PREPARE's jobs** (the logos, the dome, Scud packs) go on while the app is
  away (~200% CPU): they are made once, and stopping them would only make the
  player wait longer. Android may end the app; they start again next time.
- **Checked on the Pixel 3**: HOME in the attract, in the menus and in a race;
  away, the app at 0.0% CPU (`top`); back, the board goes on (the state dump's
  board frame moving), in a race with the pause menu up. Screen off
  (POWER): 0.0%. HOME, then `am kill`: the EEPROM file written at the HOME
  second, the app starts again normally.
- **Checked again (2026-12-17, v0.1.12 from the release, for the guide's
  14b)**: HOME in a race; `app away: board held, EEPROM saved (frame 4867)`,
  the EEPROM file's time the HOME second; back by `am start` (the task
  brought to the front): `app back`, the pause menu up. But `top` read
  **221%** five seconds after HOME: `top -H` put it on the recompiler's
  three `jit` threads (nice 10), finishing the blocks queued at the start
  (v0.1.12's first start: its kept code "not for this build" and being
  made again). 25 s later 0.0%. So the board holds at once; translation
  already queued runs out, as PREPARE's jobs do. The multicast lock:
  "Multicast Locks held:" empty while away, `cab603-link` back in front.

### Phase 5: long play and speed in the app (2026-12-11)

- **22 minutes** of PE BEGINNER races back to back (`--drive 2900`, coin and
  start every 24000 frames), F10 dumps at 10 and 22 minutes (`history.csv`,
  a row a second): no crash; 53694 board frames in 1314 s (~71% of the
  arcade's pace on average); memory 1243 -> 1302 MB resident (VmHWM
  1.73 GB; the phone had ~650 MB available). The board took 13-17 ms a
  frame in the attract (game mode 05) and **24-29 ms in a race (0x11)**,
  so races ran at ~30 board frames a second (about half speed); 16-22
  pictures a second.
- **Not heat**: the gold cores were at their full clock at the dump (2803
  MHz). Temperatures: `dumpsys thermalservice`'s "Current temperatures from
  HAL" block (the first block it prints is a stale cache: the per-minute log
  of this run read that one and is useless).
- **Where the race's time goes** (same phone, same race with the autopilot,
  ms a frame): headless without pictures 18.9 (board and sound; 92% of real
  time); headless `--gpu` 25.7 (the scene and the picture on the same
  thread); the app: the board alone ~24, the scene another 7-9 on the game
  thread. Without the autopilot (the car against the wall) the race is
  lighter (14.4). The app's game thread is at 99% of a gold core (the dump's
  `threads.txt`); the picture thread (SDLThread) ~35%, sound ~19%.
- **The sound thread in the app** (`--env M3_SOUND_INLINE=1`, runs
  alternated): 27, 26.6 and 33 board frames a second in the race: no clear
  difference, while headless it is clear (94% -> 120%, without the
  autopilot). In the app something else holds the game thread back: the
  board takes ~25% longer than headless with the picture thread and the GPU
  beside it (shared memory bandwidth? a guess), and the scene is built on
  the game thread.
- **Scud Race Plus and the dome on the phone**: both race (Scud: the board
  16 ms a frame in its race; the dome's race as PE's).
- **Next for speed**: the scene off the game thread: done ("Phase 5b"
  below).
### Phase 5b: the scene off the game thread (2026-12-11)

- **What changed**: the 3D scene is built on a thread of its own, from a copy
  of the Real3D's memories that takes only the changed pages (TECHNICAL 5a
  "The scene thread").
- **The Pixel 3, a 7000-frame PE BEGINNER race with the autopilot** (the
  hand-over's `am start ... --drive 2900` run, both ways one after the
  other):

  | | scene thread | `--env M3_SCENE_INLINE=1` |
  |---|---|---|
  | board frames a second in the race (5 s windows) | 55.6-57.5 | 37-44 |
  | board ms a frame | 17.4-17.7 | 17.3-21.6 |
  | the game thread's scene ms a frame (with the copy) | 0.0-0.1 | 4.5-6.2 |
  | time dropped for being slow / frames late | 3.1 s / 1457 | 33.3 s / 3663 |
  | slow-game lines | 4 (from frame 5913) | 19 |

  The scene thread built for 34.8 s in all (~6 ms a scene); 726 MB copied
  in 7000 frames (~100 KB a frame); 25 scenes replaced before they were
  built. **The board keeps the arcade's pace in the race now**: the 4
  slow-game lines still count frames over two frames late, but 280-284
  board frames ran in each 5 s (57.5 a second is full pace). The board's
  own time also fell in the late race (~21 ms -> 17.5 ms) with the scene
  off its core (its caches? a guess). This run's inline numbers are better
  than the earlier measurement (37-44 against ~30 frames a second); why is
  not known (heat or other apps, a guess).
- **What is left**: the pictures. ~20 a second in the race (the renderer
  ~40 ms a picture, the tile layers ~9 ms) at the app's render scale,
  while the board runs at full pace under them. Next: where the renderer's
  40 ms go on the Adreno 630 (GPU time or the CPU's recording; the render
  scale, the bloom, the shadows).

### Phase 5c: the app's pictures (2026-12-11)

- **Where a picture's time went** (`M3_LOG_GPU_TIME=1`, `--env` in the
  app: a line every 5 s from the renderer, timestamps written round
  `draw()`'s and `present()`'s submits, the CPU's waits timed): the Pixel 3's
  PE race at 1440x720 (the app's 720 lines, no MSAA, no bloom, the arcade's
  filter): ~20 pictures a second; the GPU **35-37 ms** a picture, the CPU's
  recording 4.3 ms, the present's blit 0.6 ms, the acquire 0.1 ms, the tile
  layers ~9 ms. The picture thread is serial: `present()` waits for the
  draw's fence, the next `draw()` for the present's, so the CPU's part and
  the GPU's never overlap; but the GPU was most of it.
- **Not the GPU's clock**: `M3_DRAW_GAP_MS=N` (headless, with
  `M3_DRAW_REPEAT`) idles N ms after each picture as a window does; the
  GPU's own time stayed ~18 ms with gaps of 0, 10 or 20 ms. Not texture
  uploads either (`sheets uploaded` in the line: 0-2 in 5 s of racing).
- **The cost moves with the frame**: five frames of the same autopilot race
  (`--dump-3d` on the laptop, timed on the phone with `--from-3d`): 17.6 to
  34.6 ms at 1440x720, ~80,000 triangles each. The heavy frames (a wide view
  over the stands) scale with pixels (34.6 ms at 1440x720, 13.4 at 720x360:
  ~25 ms a million pixels over ~7 ms fixed); the light ones hardly (17.6
  against 14). Both 3D viewports of a race frame are real content (the world;
  the fence and far cars), not drawn twice.
- **The shader's unused code was the cost.** Throwaway builds of
  `model.frag`, timed on two frames (5200 heavy, 5800 light; ms, each pair
  repeated to 0.1 ms): as it was 34.6 / 17.6; no `discard` 28-29 / 31.4; no
  lighting 29.7 / 32.8; one texel fetch for the bilinear 25.3 / 26.5; all
  three 7.0 / 7.6; no glow maths 33.0 / 31.9; **without the smooth and sharp
  filters' code** (never run with the arcade filter: a uniform test skipped
  it) **10.5 / 11.1**. Single cuts making the light frame slower, and dead
  code costing 3x, point at the compiled shader (its registers, so how many
  fragments the Adreno keeps in flight), not at the work done: a guess, the
  driver's compiler gives no statistics here.
- **The fix**: the filter is `model.frag`'s specialization constant
  `FILTER`; the pipelines are made for the filter in use (`pipe_filter`) and
  made again by `draw()` when the setting changes. Pictures the same to the
  pixel on the laptop for filters 0, 1 and 2 (a race frame, against the
  build before). On the phone with the arcade filter: 10.1-11.1 ms on three
  race frames (17.6-34.6 before); smooth (1) still 28-34 ms (the phone's
  default is the arcade's).
- **The app's race after it**: the GPU 11.7-12.2 ms a picture, **~31
  pictures a second** (20 before).
- **A/B in the app** (four 5200-frame races back to back, `--env
  M3_TEX_FILTER=1` / `0`, i.e. the slow shader against the fast one): smooth
  19-21 pictures a second (GPU 33-37 ms), arcade **32-34** (GPU 11.4-12.8
  ms). The board's time a frame in the race varied from run to run, not with
  the filter: the first smooth race kept the arcade's pace (no slow-game
  lines), the second ran 20.3-20.7 ms a frame, the arcade races 21.0-21.3 ms
  (time dropped 2.8 / 9.7 s smooth, 9.2 / 12.6 s arcade). Phase 5b's run
  measured 17.4-17.7 ms. Why the board is slower in some runs is not known
  (the scheduler's core choice or the memory shared with the GPU: guesses).
- **Next**: the board's 17.5 -> 21 ms in the race (which core the game
  thread gets; `threads.txt` of an F10 dump), then overlap the picture
  thread's CPU part with the GPU (draw and blit in one submit, two command
  buffers and fences), worth ~5 ms a picture.

### Full speed, stage 1: the board's spread is the phone's heat (2026-12-12)

The question (plan `local/plans/android-fullspeed.md`, stage 1): why the
board took 17.5 ms a frame in some of the Pixel 3's races and 20-21 ms in
others. **Not the core choice: heat.** Measured with the app's PE race
(5200 frames, the autopilot), sampling every 5 s each thread's share of a
core and its last core (`/proc/PID/task/*/stat`), the gold cluster's clock,
and the thermal service's cooling devices (`adb shell dumpsys
thermalservice`: `Thermal Status`, `thermal-cpufreq-4` = the gold cores'
cap, 0 = none).

- **The game thread runs at 100% of a core in the race** (it moves between
  gold cores 4-7 every few seconds; scene ~28%, sound ~23%, the window's
  thread ~60%). So a slower frame is more CPU time, not waiting.
- **Not the sound thread**: the board's wait for it at the frame's end is
  0.0 ms a frame (now in the "slow game" line: "waiting for the sound
  thread", and "its work", the sound thread's ms a frame).
- **Not the picture thread's load**: pictures capped at 20 a second
  (`M3_PICTURE_MS=50`) left the board as slow as uncapped (A/B/A/B).
- **Pinning makes nothing better**: the game thread alone on core 7
  (`M3_GAME_CPU=7`), or with scene, sound and the window's thread on 4-6:
  24-26 ms (the phone was warm by then).
- **The races slow as the phone warms**: back to back 17.2 (cold), 20.7,
  21.4, 26, 26, 24 ms; with `Thermal Status` 0 ~21 ms and the sound's work
  5.0 ms, with status 1 ~24 ms and 5.9 ms: both threads ~17% slower, a
  clock cap. `scaling_cur_freq` kept saying 2.65 GHz; the cooling device
  `thermal-cpufreq-4` showed the cap (9-13 in a warm race). The battery's
  charging limiter was on too (charging over USB during tests heats it).
- **The start's compiling heats it first**: the recompiler compiles the
  whole block cache at each start (9200 blocks), three `jit` threads at
  100% of three gold cores for ~50 s, i.e. until about the race's start;
  even from cold (cap 0) the cap was 9 by 60 s.
- **The JIT on the silver cores** (`M3_JIT_CPU=0-3`): the cap stayed 0
  until ~85 s and the board ran **17.8 ms** a frame at the race's start,
  then 21 ms as the race's own heat raised the cap to 9 (the compiling then
  took > 100 s, still running through the race).
- **So**: at full clock the board is ~17.5 ms a frame, right at the 17.4 ms
  budget, and any heat drops it to 20-24. Fixes are less work (the plan's
  stages 2 and 5), less heat at the start (compiled code kept between
  starts, or the compiling on the silver cores), and less heat overall
  (stages 3-4 make the picture thread cheaper, not hotter, if pictures are
  capped at the board's pace).
- **Testing from now on**: note `thermal-cpufreq-4` with each race and start
  races from a cool phone (cap 0); compare A/B runs alternately, never in
  blocks. The runner: a bash loop as Phase 5c's, plus a sampler of
  `/proc/<pid>/task/*/{comm,stat}` (fields 14+15 CPU ticks, 39 the core)
  and the `dumpsys thermalservice` line.
- **Test switches added** (read once at the thread's start, Linux and
  Android; ignored on Windows): `M3_GAME_CPU`, `M3_SCENE_CPU`,
  `M3_SOUND_CPU`, `M3_JIT_CPU`, `M3_MAIN_CPU` (the window's thread), each a
  core list like `4,6-7` (`plat::pin_thread`, `plat::parse_cpus`);
  `M3_PICTURE_MS=N` (the window: at most one picture every N ms).

### Full speed, stage 1b: the compiled code kept between starts (2026-12-12)

The start's compiling (stage 1's heat) is gone after the first start: the
machine code is kept in `cache/<set>/code-android-arm64.bin` (8 "The kept
code"). Headless on the Pixel 3: start 46 s (compiling the 17,937 blocks
on the gold cores) -> 2 s (0.53 s loading); loaded code EXACT against the
phone's interpreter. The app (measured in stage 2, below): the first start
compiles and writes the 22 MB code file and still raced at 97.4% of the
arcade's pace; later starts load it (no compiling) and reach the game in
at most ~8 s; the gold cap stayed 0 at the race's start and through it.

### Full speed, stage 2: the board's profile on the Pixel 3 (2026-12-12)

Plan `local/plans/android-fullspeed.md`, stage 2. The phone cool (the gold
cap `thermal-cpufreq-4` 0 before and after every run), on USB at 100%
battery (not charging), the kept code loaded.

- **Race speed, headless** (PE BEGINNER, autopilot `--drive 2900`, sound
  on, no pictures): to frame 2900 20.4 s, to 6900 66.0 s, so **11.4 ms a
  board frame in the race** (budget 17.4). Frame 3000 is the course's
  "decided" screen, 4500 mid-race (lap 1, 301 km/h): the window is the race.
- **The app's race** (5200 frames, `am start ... --drive 2900`): 97.4% of
  the arcade's pace on the first start (compiling), 97.4% on the second
  (kept code), then three races back to back with no rest: 97.7, 97.7,
  97.5%; each ~2 s dropped and 68-85 frames late in all, no "slow game"
  line in any (no 5 s window behind), board 57.6 s for 5200 frames
  (11.1 ms average with the attract); the cap stayed 0 throughout (~8
  minutes of play; battery 30 C after).
- **Why stage 1's 17.5-21 ms are not seen now** is not known. Guesses:
  stage 1's runs heated the phone by charging (its limiter was on then)
  and by the start's compiling on the gold cores; stage 1b's generated
  code differs too. Not tested A/B.
- **The profile** (`simpleperf record -p PID --duration 40`, attached 30 s
  into a headless 8000-frame run, 208,067 samples; `report --sort comm`,
  then `--comms cab603_headless --sort symbol`; the NDK's simpleperf pushed
  to `/data/local/tmp`). Threads: the game thread 77.2%, sound 19.2%, the
  three `jit` threads 3.6% (333 blocks not in the kept file, compiled in
  the race). Within the game thread:

  | where | share of the game thread |
  |---|---|
  | translated code (anonymous memory, "unknown") | 59.5% |
  | `ppc::Cpu::run`: the loop calling one block after another | 17.6% |
  | memory helpers `h_ld32/h_st32/h_ld64/h_st64/h_ld16` | 4.6% |
  | `h_codehit` (each store checked against translated code) | 3.9% |
  | float helpers `h_rs/h_fromf/h_fprf/h_bitsd/h_dbits/h_tof`, `d2_fctiw` | 4.2% |
  | the drive board (`DriveBoard`, `z80_step`) | ~2% |
  | Model 3 devices (`read64/write64`, `real3d_dma`, 315-5881) | ~1.6% |
  | poll-loop skipping (`skip_poll_loop`, `exits_after`) | 1.3% |
  | the interpreter (`step`, `op31`, `Bus::r32`) | ~1.6% |

  The recompiler's own count: 99.6% of instructions run translated, 865 M
  block calls of **6.3 instructions** on average, so `Cpu::run`'s share is
  the return to the loop after each short block (the interrupt and DEC
  checks, the table lookup, the budget, `tick`), not interpreting (0.4% of
  instructions; inferred from the counts, not annotated). Poll loops
  skipped: 77.8% of the CPU's cycles (so stage 5d is already working).
- **The sound thread** (beside the board; the board waits 0 ms for it):
  `Scsp::dsp_step` 45% of it, `Scsp::sample` 5.8%, the 68000 and its reads
  ~14%, the DSB2 ~7% (MPEG 1.9%), `__rt_sigprocmask` 2.6%.
- **Decision**: the board is no longer what holds the phone back when cool
  (11.4 ms of 17.4). Stage 5 waits. If more board speed is wanted later
  (heat, slower phones): 5a, in this order: blocks that jump to the next
  block without returning to `Cpu::run` (block linking, up to ~17%), then
  inline fast paths for `h_codehit`, RAM loads / stores and the float
  conversions (~12%). Next is a long-play check (heat over 20 minutes).

### Full speed, stage 2b: 21 minutes of races in the app, heat (2026-12-12)

Plan `local/plans/android-fullspeed.md`. The app (kept code), PE, 72000
frames: coin and start every 24000 frames (races from 2900, 26900, 50900),
`--drive 2900`, gas held to 900 frames before the next coin; the phone on
USB (99%, not charging), cool at the start (gold cap 0, CPUs ~33 C,
battery 27 C). `dumpsys thermalservice` sampled every 30 s (the "Current
temperatures from HAL" block; `thermal-cpufreq-4` the gold cores' cap).
```
P=""; for b in 0 24000 48000; do P="$P$((b+1300)):coin,$((b+1400)):start,$((b+1500))-$((b+1560)):start,$((b+2200))-$((b+2260)):start,$((b+2900))-$((b+23900)):gas,"; done
adb shell rm -f /sdcard/Android/data/org.cab603.app/files/log.txt   # else an old "game frames in" ends the wait
adb shell am start -W -n org.cab603.app/.Cab603Activity --es args "'--frames 72000 --drive 2900 --press ${P%,}'"
```

- **The whole run: 72000 frames in 1273.7 s, 98.3% of the arcade's pace**;
  21.9 s dropped for running slow, 12112 frames late; no crash; 45499
  pictures (35.7 a second on average).
- **The heat**: the gold cap 0 for the first ~4 minutes (gold up to 78 C
  in race 1), then 9, from ~11.5 minutes 13 (one sample 11), 13 at the end;
  the silver cap (`thermal-cpufreq-0`) 0 throughout. Battery 27 -> 37 C.
  The gold cores' frequency table (`cpu4/cpufreq/scaling_available_frequencies`,
  with 2803 MHz on top) puts cap 9 at ~2.0 GHz and **cap 13 at ~1.69 GHz,
  60% of full**, if the cap counts steps down that table (inferred: it
  fits the board below, not read from the driver).
  `scaling_max_freq` does not show the cap.
- **The board under the cap**: races 1 and 2 (cap 0-9, then 9-13) were
  never 5 s behind; race 3 (cap 13, from ~15 minutes) ran its board at
  **17.7-20.0 ms a frame** (28 "slow game" windows of 5 s, about 140 s
  behind, ~87% of the pace in them); the attract between races 16.4-17.5
  ms (20 windows). 11.4 ms x 2803/1690 = 18.9 ms: the board scales with
  the clock. The sound thread's work stayed 5.5-6.6 ms; the board never
  waited for it.
- **The pictures under the cap**: 9 "slow pictures" lines (from ~7
  minutes): 19.8-25.5 pictures a second while the board kept 57.4-59.3,
  the picture thread's **tile layers 25-45 ms a picture** (renderer 5-14
  ms): the CPU-built tile layers are the pictures' weak point when hot.
- **Decision**: heat does slow the phone after ~15 minutes, so the board
  needs less work: **stage 5a next** (block linking first: up to ~17% of
  the game thread, stage 2's profile; then inline fast paths for
  `h_codehit`, RAM loads / stores and the float conversions). The tile
  layers (stage 4) after, for the pictures when hot.

### Full speed, stage 5a: block linking on the Pixel 3 (2026-12-12)

Plan `local/plans/block-linking.md`; how it works: 8 "Block linking". The
headless race on the phone (PE BEGINNER, `--drive 2900`, sound on, kept code,
`--mem-every 1000`: the time from frame 3000 to 7000), builds alternately
with 60-90 s between runs, the gold cap 0 (`dumpsys thermalservice`):

| build | 4000 race frames | a frame |
|---|---|---|
| before | 46.79, 46.84, 46.79, 46.89 s | 11.71 ms |
| linked, tick per block | 44.97, 44.77, 45.26, 44.88 s | 11.24 ms |
| linked, tick per chain | 43.91, 43.92, 43.77 s | **10.96 ms (-6.4%)** |

(One more "tick per chain" run, the sixth in a row without a rest, took
45.0 s with its boot slowed too: heat, not counted.) 70.6% of block entries
linked. A profile of the first linked build (simpleperf, 30 s of the race):
`Cpu::run` still ~14% of all samples, its hot spots the divide in `tick`
(gone in the second build), the return from the block and the next entry's
load; then `h_codehit` 4.0%, `h_ld32` 2.2%, `h_st32` 1.6%, `h_rs` 1.4%,
`h_fromf` 0.9%, `h_fprf` 0.7%. Under stage 2b's cap 13 the race's board
would be ~18.2 ms (10.96 x 2803/1690), still over 17.4: the next step is the
helpers' inline fast paths (the plan's step after linking).

**Step 2, the helpers as macros** (8 "The helpers as macros"): the same
race, kept code made by each build (new: 25.6 MB, 72.7 s to make; old
22.1 MB), alternately with 90 s rests, gold cap 0:

| build | 4000 race frames | a frame |
|---|---|---|
| linked (607bcef) | 43.90, 43.75, 43.75 s | 10.95 ms |
| helpers as macros | 44.25, 44.27, 44.41 s | 11.08 ms (+1%) |

No gain on the phone (laptop -12%). simpleperf, 30 s of the race,
`--sort dso`: before, translated code 64.1% + the helpers ~13.6% (in the
binary) = 77.7%; after, translated code alone 77.7%: the inlined bodies cost
what the calls did (why: the next heading, MIR's ARM64 code); `Cpu::run`
unchanged at ~11.4%.

### Why the inlined helpers did not help on ARM64: MIR's ARM64 code (2026-12-12)

How found (`tools/dev/kept_profile.py`): the kept code file
(`code-android-arm64.bin`, version 2) is one executable map in the process (`load_code`), so
simpleperf's sample addresses (`simpleperf dump`, the `ip` lines) minus the
map's start (`/proc/PID/maps`, the one anonymous r-x map of the file's
size) give offsets into the file's regions laid end to end; each block's
code runs from its offset to the next block's. The NDK's `llvm-objcopy -I
binary -O elf64-littleaarch64` then `llvm-objdump -D` disassembles them.
The race on the Pixel 3 (`hl_inl`, PE BEGINNER, `--drive 2900`, kept code),
20 s from 45 s after start: 99,597 samples, 59.5% in translated code
(all threads counted); 290 of 5,164 blocks hold half of that.

- **What MIR's ARM64 back end lacks** (`mir-gen-aarch64.c`, our MIR
  `dc2c763`): no logical immediates (`and` / `orr` / `eor` only register
  forms), so every mask (`& 7`, `& 0xff00`, `& 0xffff`) is a `mov xN, #imm`
  first; no byte reverse (MIR has no byte-swap instruction at all), so each
  `bs32` is 11 instructions where clang's helper was one `rev`; a 32-bit
  result used as an index gets a `mov wN, wN` (zero extension).
- **Where the translated code's samples fall** (instruction classes; the
  classes overlap a little, samples skid): constants made by `mov #imm`
  for a logical op or compare 18.7%; block entry (callee-saved registers
  saved, the guest registers loaded from the context) 15.8% and exit 2.8%;
  byte swaps 13.6%; the code-hit checks of stores ~10.5%; `mov wN, wN` 2.8%.
- **A hot block**: 0xc8e0 (the hottest, 13 PowerPC instructions: `stfsu` and
  `stfs` of f20-f31 to the stack) is 1,140 ARM64 instructions; each store's
  usual path is ~65: the code-hit test (three bitmap bytes looked up, each
  index and bit with masks built by `mov`), the page lookup, the range
  check, the float conversion, the swap, the store. As calls (before), the
  swap and code-hit were a branch to clang's short code; inlined, MIR's
  longer code costs about the same: so no gain on the phone, while x86's MIR
  has immediate forms and the calls there cost more (laptop -12%).
- **What could be cut** (plan `local/plans/arm64-codegen.md`): the code-hit's
  middle lookup (`h_k`) is the first or the last line whenever `len` <= 64
  (every access but `stmw` / `lmw`), so two lookups do; logical immediates
  in MIR's ARM64 back end (a patch to MIR); a `rev` for the swaps (a MIR
  instruction, or a helper in the context table on ARM64 only); fewer
  block entries (more linking).
- **Step 1 done** (8 "The code-hit test with two lookups"): the race's
  board on the Pixel 3 11.0 -> 10.7 ms a frame (-2.9%), laptop -2.5%.
- **Step 2 done** (8 "Logical immediates in MIR's ARM64 back end"): our
  patch to MIR; the Pixel 3's race board 10.7 -> 10.2 ms a frame (-5.4%).
- **Step 3 done** (8 "A byte-swap instruction in MIR"): a second patch,
  `bswap` / `bswaps` (`rev` on ARM64); the Pixel 3's race board 10.1 -> 9.0 ms a frame (-11.4%).

### Block entry on ARM64 after steps 1-3: arriving at a block, not its prologue (2026-12-12)

How found: `tools/dev/kept_profile.py` on the Pixel 3's race (`hl_bs`, kept
code `code-v5`, PE BEGINNER, `--drive 2900`, 25 s from 45 s after start;
`simpleperf dump` run on the phone and filtered here, as the phone's grep
rejects `\s`), and temporary counters in `Cpu::run`'s chain on the laptop
(headless race, 6000 frames, autopilot; removed after).
- **The profile**: 57,875 samples, 54.0% in translated code; of those,
  entry 19.4%, `mov #imm` 8.2% (was 18.7%), exit 3.4%, `mov wN, wN` 2.5%,
  code-hit tests 9.5%. Of the entry, 7,161 samples (22.9% of the
  translated code's) are on each block's **first instruction** (`sub sp`):
  the cost of getting there (the dispatcher's indirect call, branch and
  instruction-cache misses over ~20 MB of code, sample skid), not the
  register saves after it. `Cpu::run` itself is 10.5% of the process. So
  moving from one block to the next is ~23% of all samples.
- **Spills are smaller**: loads / stores on MIR's stack frame 5.3% of the
  translated samples, the context's 3.1%. Blocks touching many registers
  copy them context -> stack at entry (0x1b08, an `lmw`-like run).
- **How blocks end** (laptop, 470M ends): 64% at a conditional branch;
  25% of all fall through (the next block starts at the next
  instruction), 23% jump back, 16% to the block's own start, nearly all
  short loops (<= 9 instructions), which leave the chain every turn so the
  poll skip can see them; only 1.2M of those turns are CTR loops.
- **One wait loop is most of them**: 0x4c9a0 (`cmplw r2,r0; lbz r2,0(r3);
  beq 0x4c9a0`; r3 = 0x73798e, main RAM, r0 = r2 = 0): 39M turns. The poll
  skip says "not pure" (`poll_loop_pure`: r2 is read before the turn writes
  it, a value carried over), but the loop is rotated: once a turn leaves r2
  as it was, every later turn does the same until an interrupt.
- Plan (`local/plans/arm64-codegen.md` step 4): 4a the poll skip for such
  loops and no chain break for loops known not to be polls (done, section
  8); 4b blocks that run on past a conditional branch not taken (tried:
  fewer calls, no faster; section 8 "Blocks that run on past a bc not
  taken"); 4c loops inside a block (not planned).

### The process ends with the app (2026-12-31; `GameActivity.java`; Cab603's issue #12)

- **The fault**: after `main` returned, Android kept the process. The next start came into it,
  and SDL's `onCreate` (`mSDLMainFinished`) called `System.exit(0)` with the new window
  already on top: "Process ... has died: fg TOP" in the log. Android 14 (a Pixel 3) starts the
  app again by itself; elsewhere it may look like a crash at the second start.
- **Fix**: the process is killed once both `main` has returned and the closing window is
  destroyed, whichever is last (`main` may still be saving). Killed, not exited:
  `System.exit` runs the C++ destructors under threads still running.
- **Checked** on the Pixel 3 under an app id of its own, three starts in a row: before, the old
  process was there at each start and `System.exit` was called; after, none is left and it is
  not. Then with Scud Race Plus itself: three starts that ended by themselves, and five swiped away
  while the game ran (the task removed, mostly after Home): each next start came up in a new process,
  the title screen seen on two in a row, no crash in the log. Not a race, and not the reporter's phone
  (Galaxy S24 Ultra, Android API 37), so whether this is all of their crash is not known.
- **Not the kept code**: the headless `scudplus`, started three times there, loaded it each time.

### Started with the phone locked (2026-12-13; `src/main.cpp` `make_surface`)

- **The crash** (open since 2026-12-12, phase 3): started by `am start`
  under a secure lock screen, the app died at once in the driver's
  `CreateAndroidSurfaceKHR` (fault address 0x98) from
  `Android_Vulkan_CreateSurface`. SDL 3.2's `onNativeSurfaceDestroyed`
  (the activity's thread, under `Android_ActivityMutex`) releases the
  window and sets `native_window` to null, but leaves the window property
  `SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER` set; `SDL_Vulkan_CreateSurface`
  reads `native_window` without that lock. Our check (the property, and
  `in_background`, which the event watch sets only when SDL pumps) passed and
  the window was gone by the call: a null window to the driver.
- **Fix**: on Android the surface is ours: SDLActivity's static
  `getNativeSurface()` through JNI, `ANativeWindow_fromSurface` (our own
  reference: null when there is no surface), `vkCreateAndroidSurfaceKHR`,
  then our reference released (the Vulkan surface holds one). No window: try
  again every 50 ms (the first surface) or at the next picture
  (`remake_surface`). A swapchain that fails because the surface went while it
  was made no longer ends the program: `present()` makes it again when the
  window is back. The PC keeps `SDL_Vulkan_CreateSurface`.
- **Checked**: started under the lock screen, the app stays up waiting (no
  tombstone); unlocked, it made its swapchain and ran (600 frames).

### The Pixel 3 measured again (2026-12-17; guide 14c)

The runs of the guide's chapter 14c, with today's `main` (headless built
for 14a, the app v0.1.12 from the release), the phone cool (gold cap 0
before each timed run), not charging:
- **The board's race headless**: PE BEGINNER, `--drive 2900` with
  `2900-7000:gas` pressed, sound on, kept code, the race's 4000 frames
  (3000-7000) from `--mem-every 1000`: **9.12-9.15 ms a frame** (the first
  run 9.31: 610 blocks not in the kept code compiled in it); 83.4% of block
  entries linked (70.6% at stage 5a). Three races back to back: the cap
  stayed 0, battery 34 C: the board alone does not heat this phone.
- **The autopilot steers only** (`drive.h`: gas and brake are the
  script's): `--drive` without gas pressed, the car coasts from the rolling
  start (PE 320 -> 125 km/h, 8.5 ms a frame; Scud's courses crawl at
  13-14 km/h or stop). Every run that means a race presses gas.
- **The profile** (simpleperf 20 s from 35 s): game thread 76.8%, sound
  23.2%; of the game thread translated code 75.7%, our program 23.4%, of
  which `Cpu::run` 52.6% (~12% of the game thread; 17.6% at stage 2),
  `DriveBoard::run_frame` 6.1%, `exec_opcode` 4.7%.
- **The app's pictures** (Scud's BEGINNER DAY by this phone's settings,
  `M3_LOG_GPU_TIME=1`): arcade filter GPU 12.3-15.2 ms, 31-35 pictures a
  second; smooth 31.7-44.8 ms, 17-21 a second (Phase 5c's figures hold).
- **Packs**: BEGINNER DAY's made on the phone in 72.0 s (laptop 47.7 s)
  and SUPER BEGINNER's in 100.8 s (laptop 42.1 s), both byte-identical to
  the laptop's; SB's **peak 405 MB** resident (`VmHWM` each second; 622 MB
  before the ROMs were mapped, 2e). The grafted BEGINNER DAY race: the
  same 14 autopilot lines on phone and laptop (phone 185% of real time
  without pictures, laptop 459%).

### Vulkan through loaded pointers: volk (2026-12-20; issue #3 step 1; `CMakeLists.txt`, `vk_renderer.*`)

- **Why**: custom GPU drivers on Android (issue #3, plan
  `local/plans/android-custom-driver.md`) come as a library handle at run
  time; a renderer linked against `libvulkan` cannot use them.
- **What**: **volk** (MIT, Arseny Kapoulkine; fetched at the
  `vulkan-sdk-1.3.296.0` tag, as the fetched headers) is compiled into
  `m3_video`; `VK_NO_PROTOTYPES` on it (public), so every `vk*` name is
  volk's global pointer. `VkRenderer::init` opens the loader
  (`volkInitialize`: `libvulkan.so.1`, `vulkan-1.dll`, Android's
  `libvulkan.so`), or takes a given `vkGetInstanceProcAddr`
  (`VkRenderer::use_loader`, for a custom driver, before `init`);
  `volkLoadInstanceOnly` after the instance, `volkLoadDevice` after the
  device (device calls straight to the driver: one device a process).
  Nothing links libvulkan now (Linux `ldd`, Windows imports checked);
  Windows' `dlltool` import library is gone.
- **Android's surface**: `vkCreateAndroidSurfaceKHR` is now looked up
  through our loader, not SDL's (`SDL_Vulkan_GetVkGetInstanceProcAddr`):
  with a custom driver the instance comes from a different loader. The
  desktop windows still have SDL make the surface (the same system loader
  library both ways).
- **Checked**: `tools/dev/regress.sh` all seven races and the exactness
  checks pass (pictures included); `ctest`; Windows under Wine (`win_check.sh
  race`: same, `window`: the race drawn); the Linux window (`--size
  960x540 --unthrottled`) to a race picture; the Pixel 3 headless (a race
  frame drawn right; `ft.sh` of guide 14a: the same times as before, see
  below); the app on the Pixel (a debug build, put on after uninstalling
  the release one, the maintainer's OK: the phone is for testing only;
  `dayto2pe.zip` pushed to its `files/roms/`): PREPARE, then the attract's
  3D drawn. **Not checked**: real Windows. The Pixel now holds a
  debug-signed app: a release APK needs `adb uninstall org.cab603.app` first.
- **The Pixel 3's driver and the baseline** (2026-12-20, before volk):
  `cmd gpu vkjson`: Adreno 630, API 1.1.128, driver 512.490.0 (Qualcomm's).
  `ft.sh`, ms a picture (4x MSAA + bloom / bloom / plain): 2160x1080 124.8 /
  70.4-70.9 / 62.1; 1280x720 67.0-67.3 / 38.7-38.9 / 33.8-34.2; 960x540
  48.4-48.8 / 28.0-28.1 / 58.6-59.5 (the slow clock level, as on 12-17).
  With volk: 124.5 / 70.6 / 64.3; 67.0 / 38.7 / 33.7; 48.6 / 28.1 / 59.9:
  the same within the phone's spread. Turnip (step 3) gives a630 Vulkan
  1.3, so the renderer would take its 1.3 path there.

### Custom GPU drivers: libadrenotools (2026-12-20; issue #3 steps 2-3; `src/core/platform/gpu_driver.*`, `main.cpp`, `frontend.cpp`)

- **What the player sees** (Android, Qualcomm and, since 2026-12-20 after v0.1.15, Arm GPUs: vendor 0x5143 or 0x13B5, `gpu_driver::supported`):
  Settings > Display, after Menu colour: **GPU driver** (System, then each
  installed driver by a short name, `Driver::short_name`: "Turnip v26.0.0
  R8"), **Install GPU driver…** (Android's document picker on a zip),
  **Remove GPU driver** (when one is chosen). A choice is used from the
  app's next start. The GPU driver row's help ends "Now: <the GPU>, <the
  driver's own name and version>" (`VkRenderer::driver_info`: Vulkan 1.2's
  driver properties, else Qualcomm's number as a Vulkan version,
  512.490.0); an install's, a removal's or a fallback's news stands in for
  the rows' help (the help has two lines).
- **The zip**: the kind the Android emulators take (AdrenoTools'
  packaging): `meta.json` (`name`, `driverVersion` or `packageVersion`,
  `libraryName`) beside the `.so`, at the root or in a folder; or else a
  zip with exactly one `.so` (we write its `meta.json`). Read whole through
  `SDL_LoadFile` (the picker's `content://`), unpacked with miniz into
  **`<internal files>/drivers/<name and version>/`**
  (`SDL_GetAndroidInternalStoragePath`, `/data/data/org.cab603.app/files`):
  Android refuses to run a `.so` from the external folder where our ROMs
  are. Unpacked into `<folder>.part` first, then moved in; a driver of
  the same name and version replaced. Paths with `..` are skipped; a
  `libraryName` with one is refused. `settings.ini`: `gpu_driver = <folder>`
  (Android only; empty: System).
- **At start** (`main.cpp`, before `VkRenderer::init`): the chosen
  driver's folder found -> `adrenotools_open_libvulkan(RTLD_NOW,
  ADRENOTOOLS_DRIVER_CUSTOM, ..., <native lib dir>/, <driver folder>/,
  <library>)` -> `dlsym(vkGetInstanceProcAddr)` -> `gpu_driver::probe`
  (an instance made and a Vulkan 1.1 GPU found with that driver alone,
  all destroyed) -> `VkRenderer::use_loader`. The native library folder
  is `ApplicationInfo.nativeLibraryDir` through JNI.
- **Fallbacks, so a bad driver never stops the app for good**: not found,
  not opened or the probe fails: the log says why, `gpu_driver` cleared and
  saved, the phone's driver used this start, the reason shown in Settings.
  `VkRenderer::init` fails with it: cleared, the app ends (the next start
  is on System). A crash inside the driver: `drivers/trying` (the driver's
  name) is written before the renderer starts and removed after 8 s of
  the main loop; found at the next start, the driver is dropped with "The
  driver X stopped the app". (Left within 8 s, a working driver is dropped
  too: the player chooses it again.)
- **libadrenotools** (BSD-2-Clause, Billy Laws; with its submodule
  liblinkernsbypass, BSD-2-Clause) is fetched at commit `8fae8ce` (master,
  2024-09) for Android only (`CMakeLists.txt`, linked into `cab603_ui`).
  Its hooks `libhook_impl.so` and `libmain_hook.so` are built with the app
  and put beside `libmain.so` (`tools/build_android.sh --app`, stripped):
  it loads them from the native library folder, so the APK keeps its
  libraries unpacked at install (`useLegacyPackaging = true`,
  `extractNativeLibs=true`; the APK the same size, the installed app a
  few MB larger). Its other hooks (file redirect, GPU memory import) are
  not used.
- **The tests**: `core603_tests gpu_driver` (a zip with `meta.json` in a
  folder; again over itself; a lone `.so`; refused: two `.so`s, a missing
  library, `..` in its name, not a zip; nothing half made listed; removed;
  `short_name`). `cab603_headless` takes **`M3_VK_DRIVER=lib.so`**: that
  driver opened directly, no loader, no libadrenotools, for timing a
  driver from adb's shell: a desktop ICD by `vk_icdGetInstanceProcAddr`;
  an **Android driver is a HAL module** (Turnip's `vulkan.ad07xx.so`
  exports neither `vk*` entry point, only `HMI`): its `hw_module_t`'s
  `open(.., "vk0", ..)` gives a `hwvulkan_device_t` whose
  `GetInstanceProcAddr` is used (the layouts of Android's `hardware.h` /
  `hwvulkan.h`, 64-bit, written out in `headless.cpp`). Its GPU line now
  names the driver (`driver_info`).
- **Checked on the Pixel 3** (the app, debug build): the phone's own
  driver as before ("Adreno (TM) 630", 1.1 render passes); the rows shown;
  **Install** -> the picker (Download, list view) -> the zip tapped:
  "Installed: Mesa Turnip driver v26.0.0 - R8 Vulkan 1.4.335", folder
  made, `vulkan.ad07xx.so` there; chosen (`gpu_driver` saved); the app
  started again: the hook loaded our file (logcat `hook_impl: loading
  custom driver: /data/data/org.cab603.app/files/drivers/.../vulkan.ad07xx.so`),
  `GPU: Turnip Adreno (TM) 630` (the Vulkan 1.3 path, dynamic rendering),
  the attract's 3D and the title drawn right, `drivers/trying` gone after
  8 s. Windows (`build_windows.sh`, `win_check.sh window`) and Linux
  build and run as before (the rows are Android's alone).
- **The driver tried** (step 3, the maintainer's choice: the Turnip build
  in common use now): K11MCH1's AdrenoToolsDrivers (github.com/K11MCH1/
  AdrenoToolsDrivers, the most used; 5,200 stars), release
  `v26.0.0-rc08`, **`Turnip_v26.0.0_R8.zip`** (2026-01-08; Mesa
  26.0.0-devel, base commit e9a83d530cce, Vulkan 1.4.335; zip sha256
  e634db0f…5715): `meta.json` + `vulkan.ad07xx.so` (17 MB). Newer builds
  exist from smaller sources (whitebelyash's mainline V32, 2026-09;
  MrPurple666's T31, 2026-12). We never ship or link a driver.
- **Headless under Turnip on the Pixel** (`M3_VK_DRIVER=./vulkan.ad07xx.so
  M3_DRAW_REPEAT=2 ... --from-3d f04200.pic --gpu 1280x720 --wide
  --bloom`): `GPU: Turnip Adreno (TM) 630 (turnip Mesa driver Mesa
  26.0.0-devel (git-5ac41be677))`, the race frame drawn right (HUD, cars,
  fence, sky), 58.3 ms a picture with the read-back (2 repeats: not
  comparable with the baseline's 20 repeats without the read-back).
- **Turnip's frame times** (2026-12-20; the guide 14a's `ft.sh` with each
  line run twice back to back, the phone's driver then
  `M3_VK_DRIVER=./vulkan.ad07xx.so`, 20 draws, no read-back; ms a picture,
  system / Turnip):

  | size | MSAA 4 + bloom | MSAA 1 + bloom | MSAA 1, no bloom |
  |---|---|---|---|
  | 2160x1080 | 124.9 / **66.4** | 70.6 / **41.0** | 61.9 / **35.4** |
  | 1280x720 | 67.5 / **36.9** | **38.6** / 56.0 | **34.4** / 45.8 |
  | 960x540 | 48.8 / **27.2** | **28.4** / 40.0 | 59.0 / **34.0** |

  Where the GPU is loaded hard (MSAA 4, or 2160x1080) **Turnip is 1.7-1.9x
  faster**, every run. The light lines are not a driver's speed but the
  phone's clocks: they repeat run after run (3 runs each, within 3 ms), and
  the slow one always has "the CPU's part" up at 10-13 ms (7-8 ms when
  fast), so the governor picks a lower clock level for that load pattern
  (the phone driver's 960x540 without bloom, slower than with bloom, is
  the same thing: the baseline's "two levels" are per setting, not chance).
  100 draws instead of 20 heat the phone and both drivers slow (720p MSAA 1
  bloom 45 / 53 ms). The clocks cannot be pinned without root
  (`/sys/class/kgsl/kgsl-3d0/devfreq/*` refused). So: Turnip wins on the
  heavy settings and at the phone's full size; at 720p without MSAA the
  phone's own driver is as good or better under this governor.
- **A race under Turnip in the app** (2026-12-20, the maintainer on the
  Pixel 3, the v0.1.15 release APK): Turnip v26.0.0 R8 installed through
  Settings > Display, chosen, a race driven by hand: all fine (no frame
  rates taken).

### Custom GPU drivers on Mali (2026-12-20, after v0.1.15; issue #3's reporter asked; `src/core/platform/gpu_driver.*`, `main.cpp`)

- **The drivers**: Mesa's PanVK upstream needs the open kernel drivers
  (panfrost / panthor), which phones do not have. Community forks add a
  backend for Arm's own kernel driver on Android (`mali_kbase`,
  `/dev/mali0`), built as driver zips for the emulators (several
  `panvk-kbase-android` forks on GitHub, Mesa 26.x, Mali v6 to v14
  claimed; experimental, their own test tables; a `vkCreateDevice` failure
  reported on an older kbase). Not in upstream Mesa (searched 2026-12-20).
- **The way in is libadrenotools, as on Adreno.** Its custom-driver path
  is not Qualcomm's: it loads `/system/lib64/libvulkan.so` in a linker
  namespace of its own linked to the default one (`linkernsbypass`) and
  hooks `android_load_sphal_library` / `android_dlopen_ext` for any name
  with `vulkan.` in it (the HAL module the system loader opens: on Mali
  phones a `vulkan.<board>.so` too), opening our library instead. Only
  its other features touch `/dev/kgsl-3d0` (GPU mappings, turbo), and we
  use none. Read in its `src/driver.cpp`, `src/hook/hook_impl.cpp`.
- **Opened directly does not do** (tried first): `dlopen` of Turnip from
  the app (`M3_GPU_DRIVER_DIRECT=1` through `--env`, the Pixel, the
  release-signed app) stops at `library "libcutils.so" not found: needed
  by .../vulkan.ad07xx.so in namespace clns-4`: an app's namespace reaches
  the NDK's public libraries only, and Android builds of Mesa need
  libcutils and the like. So `gpu_driver::open` tries libadrenotools and
  opens directly (`open_library`) only if that fails (a driver needing
  the NDK's libraries alone would still load); both reasons kept in the
  message. `open_library` is also headless' `M3_VK_DRIVER` (checked on
  the laptop: `/usr/lib/libvulkan_intel.so` drew a frame).
- **Checked**: the Pixel 3 (Adreno): Turnip through libadrenotools as
  before; forced direct: the libcutils failure, back to System with the
  reason. Settings' rows now shown for `0x13B5` too, help "Adreno and
  Mali GPUs: ...". **Not checked: any Mali phone** (we have none): the
  issue's reporter asked to try a test build. A risk to watch: if a Mali
  phone's loader opened its driver by a path the hook does not see, the
  phone's own driver would run while Settings says the custom one is
  chosen; the row's "Now:" line (the driver's own name) shows which.

### The compiled pipelines kept in a file (2027-01-02; `VkRenderer::pipeline_file`)

- **Android's driver keeps no compiled pipelines itself**: some 50 were compiled at every start, twice over where the settings change the
  samples, and the screen stayed black for it. Siren603 on a Pixel 3 (Adreno 630), from the launch to the menus' sound: 21.6-22.0 s. With a
  `VkPipelineCache` written to `cache/pipelines.bin`: **7.0 s the first time, 2.6 s after** (159 KB).
- Android only (`window.cpp`): Mesa and the desktop drivers have a cache of their own, and nothing changes there. `M3_PIPELINE_FILE=F` turns it on
  in the window program anywhere, for a test. The file is the driver's own data; one of another GPU or driver (its header's numbers) is not given
  to it. Written anew when it has grown (after init and each `set_output` that makes pipelines): whole, beside it, then put in place.
