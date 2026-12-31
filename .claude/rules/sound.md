---
paths:
  - "src/core/sound/**"
---
# Sound board, SCSP, DSB2, DSBZ80 (docs/TECHNICAL 6)

From a game's folder (Cab603's headless tool; Cab603's TECHNICAL 14 for
Scud's DSBZ80 on its board, 15 for Scud's tunes in Daytona 2):
```
build/cab603_headless --frames 3000 --out out/a --save out/s --wav out/a.wav
build/cab603_headless ... --music-volume 0 --wav F     # effects alone (--sfx-volume 0: music alone; the sliders in %)
build/cab603_headless --dsb-track 0x0a --seconds 60 --out out/a --wav out/a.wav   # one DSB2 tune
build/cab603_headless --data data/scudplus --dsb-track 6 --seconds 60 --out out/a --wav out/a.wav   # one DSBZ80 tune (AF 6F n)
build/cab603_headless ... --volume 200 --wav F          # the window's Volume on the WAV (above 100: the limiter, TECHNICAL 6 "Volume above 100")
build/cab603_headless ... --engine-volume 0             # without the player's engine (TECHNICAL 6 "The engine's own volume")
M3_VOICE_LOG=0.25 build/cab603_headless ...            # each voice: its sample ROM range, pitch, loudness
M3_AUDIO_WAV=out/ui/a.wav M3_UI_SCRIPT=... timeout 20 build/cab603 ...            # what reached the device
```
- MAME's DSB2 takes some serial bytes twice and plays attract music the game
  does not ask for: check MAME's odd behaviour before copying it.
- MAME scripts: `tools/mame/scsp_keys.lua`, `dsb2_fifo.lua`, `dsb2_ram.lua`, `uart_main.lua`;
  `dsbz80_ports.lua` (the DSBZ80's port writes; compare with `M3_LOG_DSB=1`).
- The mix (TECHNICAL 6 "The mix"): SCSP at its 18-bit level (DAC mode), the
  sound board halves it, DSB2 / DSBZ80 `MIX = 0.5`: effects 4:1 against MAME's balance.
- The sample ROM's upper 8 MB: control word bit 4, the whole window (not MAME's bit 5; TECHNICAL 6
  "The sample ROM's upper half").
- Judge sound by numbers (rms, key-ons), not by listening through long WAVs.
- The sound boards run on their own thread, one frame behind the main CPU (TECHNICAL 6 "The sound
  on its own thread"); idle between frames, so touch them only outside `run_frame`.
  `M3_SOUND_INLINE=1`: on the game thread, as before (MAME comparisons).
- A game's stream swaps (`Dsb2::swap_start`, `swap_select`) are asked by its
  hooks; a board restart clears them.
