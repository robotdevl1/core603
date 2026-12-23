---
paths:
  - "src/core/ui/**"
  - "src/core/app/**"
---
# Window, menus, controls (Cab603's TECHNICAL 9, 10; docs/TECHNICAL 5a, 17)

The window is `app::run` (`src/core/app/run.cpp`) around a game's
`app::GameModule` (the hooks in `game_module.h`, by the thread that calls
them; `app::Shell` is what the shell lends them; Cab603's `cab::Module`).
Something for one game goes in its module, never in run.cpp; a hook the
shell lacks: add it to `GameModule` (per frame, never per polygon).

Test windows pop up on the maintainer's desktop: short (`timeout`), `--size 960x540`,
`--unthrottled` (maintainer's instruction). Never send XTest keys. From a game's
folder (Cab603's window `build/cab603`; its rule ui.md has its own scripts):
```
timeout 40 build/cab603 --save out/s --frames 400 --size 960x540 --unthrottled --shot-at 390 --shot-dir out/w
M3_UI_SCRIPT="2:Return,3:Return,12:Escape" M3_UI_SHOTS="1.5,10,13" timeout 20 build/cab603 --save out/s --size 960x540 --shot-dir out/ui   # --shot-dir's parent must exist (one level made)
# M3_UI_SCRIPT: T:KEY pressed, T-U:KEY held, T:=TEXT typed, PadStart a pad's Start, T:Mouse+40-25 the mouse moved (right, down), MouseLeft / MouseRight its buttons; no --press with it (--press replaces the inputs)
M3_LOG_LATE=1 / M3_PRINT_SMOOTH_T=1 timeout 60 build/cab603 ...     # game thread late / smoothing fractions
M3_UI_SHOTS_PREPARE=12,60 ...                                    # (first start) pictures of the PREPARE screen at 12 s, 60 s
M3_ROMS_DROP="2:/path/x.zip" ...                                 # (first start's ROMs screen) those files dropped at 2 s
HOME=$PWD/out/nohome ...   # the import also reads the common ROM folders (~/.mame/roms; TECHNICAL 16): an empty HOME tests roms/ alone
build/cab603 --controllers; M3_LOG_PAD=1 build/cab603 ...               # pads and wheels
M3_LOG_PAD=1 tools/dev/vwheel.py --press "3-4:steer=0.5,5-6:gas,7:up" -- build/cab603 --save S --size 960x540 --unthrottled --frames 1200   # a virtual wheel (device "<NAME> virtual wheel")
build/cab603_headless --logo out/logo.png --save out/s --no-sound --out out/lg
build/cab603_headless --arcade-pieces out/arc --gpu 1920x1080 --no-sound   # the arcade look's font.png + title.scene and title.png (M3_LOG_TITLE=1, M3_TITLE_FRAME=N)
```
Scripted inputs (`--press`, `src/core/tools/press.h`): `F-U:NAME`, names coin start
test service view1..4 gear1..4 left right gas brake aN=HEX iN=HEX.
`--env NAME=VALUE` sets a debug switch from the command line (the Android app's
launch has no environment: `--es args "'--env M3_SOUND_INLINE=1 ...'"`).
`M3_PICTURE_MS=N`: at most one picture every N ms (the picture thread's load).
`M3_SCENE_INLINE=1`: the 3D scene built on the game thread (TECHNICAL 5a "The scene thread").
`--frames` turns the menus off: menu tests leave it out and shoot with `M3_UI_SHOTS`.

After `Canvas::set_logo` / `set_pictures` / `set_title` / `set_game_font`, call `layout()`
(the atlas is packed again; the scale is kept).
Main menu: logo top right, list on the left from y 180 (9 rows fit at 16:9, ~2 more would).
Pages opened from it show tabs (L1 / R1, Q / E): a new page goes in `FrontEnd::pages`.
A new Settings row that costs the GPU goes in `Settings::QUALITIES` too (a game's: its `GameRows::set_quality`; docs/TECHNICAL 5o).

The arcade look's pieces (`data/<set>/font.png`, `title.scene`; their frames, font place and
crop: the game's registered `ui::ArcadeLook`, `arcade_look.h`) are made by the logo's job;
`Canvas::game_text(GAME_ROW, ...)` draws the game's font (Outfit until it is made); the title
picture is drawn by `title_refresh` (`run.cpp`) on a menu when the size changes. The pause and
main menus and their pages are drawn in that look (`draw_arcade_menu`, `draw_game_rows`,
`FrontEnd::arcade_menu`; Cab603's TECHNICAL 10c) when the font is there; PREPARE and the first
start's ROMs (`alone_page`) always, Outfit standing in until the font is made; `draw_ask` as
`draw_game_ask`; lay it out in the font's cells (`game_k`), not `s()`: the font's sizes are whole
multiples. Glyphs the font lacks: our own row in `game_font.cpp` (`OWN`, codes 0x80 on).
A game's own font (`ArcadeLook::font_step` / `font_cut`, its cell, colours and advances;
docs/TECHNICAL 2j): lay out with `game_cw` / `game_line_h` / `game_rule` and `fit_g` / `wrap_g` /
`width_g`, never `8 * k` or a character count (an 8x16 font gives the same numbers: Cab603 byte-equal).
The pause greys the race (`UiFrame::game_desat`, read by layer.frag / model.frag `opt.x`); a list
cut to its panel: `Canvas::clip_y` ... `clip_off()` (CPU-side, any quad). Panels: `game_panel`,
black 0.88 over a race (`panel_black`), 0.72 else.
A logo just made and shown plays `ui::play_pop` (made in code, its own SDL stream).
A logo made a new way: raise `ui::logo_version(set)` (`logo.h`); the window remakes
older ones (`data/<set>/logo.version`). Menu colours: `ACCENTS` (frontend.cpp) and the banners in `ui.frag`; a game's own in the arcade look: `ArcadeLook::menu_*` (docs/TECHNICAL 2k).

The first start: the ROMs screen stays (Outfit) while the zips are unpacked and until the
starting game's font is made (a "making the menus" row with its %, `RomsView::making`;
`Preparer::take_pieces`; `Preparer::first` runs first, the other jobs `wait_first`), then
PREPARE in the game's font. PREPARE (`prepare.*`; the logos are the core's, a game's own jobs
its registered `ui::PrepareJob` / `PrepareGroup`) opens at start-up when something is missing
and takes the first key of a script (Return = Continue in the background): with a fresh
scratch folder add a key first.

A game's own screen over its running board: a `ui::GameScreen` (`FrontEnd::show_screen`, mode
`SCREEN`), drawn at the game's pixels with `Canvas::game_area`, `game_image` / `game_image_part` /
`game_rect` / `game_text_at` (nearest); a pad's left stick bound to the steering:
`Controls::steer_on_left_stick`.

A game's own cabinet controls: `GameModule::actions()` (a `ui::ActionSet`: the bindings,
the Controls page) and `cabinet()` (their values into the board's bytes); without them the
driving cabinet's (TECHNICAL 2g).

Settings: a core line (display, sound, input) goes in `ui::Settings` (`settings.*`); a game's
line in its `ui::GameLines` (Cab603's `cab::Options`); keys, defaults and clamps in its
`load_line` / `save_lines`. A row showing a game's option: its `ui::GameRows` (`FrontEnd::rows`):
`rows(Slot)` for Settings' Display / Sound places and the Game options page, `value_text` /
`toggle` / `activate`, the main menu's Game entries (`choices` / `chosen` / `choose`), `Slot::Main`,
the pop-up (`ask_text` / `ask_accept`), the title's names (`names`) and the game's own pages
(`page` / `page_rows` / `page_back` / `edit_text`; `FrontEnd::show_page`, `page_on`, screens
`GAME_PAGE + p`). What a game asks of the shell is one `ui::Request::Game` with its own code.
A new Id in `FrontEnd`'s enum must not share a name with the canvas's fonts (`GAME_ROW`,
`TITLE`, ...): it hides them in `frontend.cpp`.
