---
paths:
  - "src/core/video/**"
  - "src/core/tools/headless.cpp"
---
# Renderer, scene walk, widescreen (docs/TECHNICAL 5, 5a-5c, 17)

The walk (`scene.cpp`) knows no game: what a game replaces, swaps, leaves
out of a car's nodes or draws there comes through `SceneExtras`
(`scene_extras.h`, `Scene::extras`, the game's object a scene; hooks that
draw get a `SceneDraw`); the HUD's layout through `WideLayout`
(`wide_layout.*`: the plain widescreen, `cover_sides`;
`VkRenderer::set_layout`). Cab603's are `RaceExtras` and `HudSpread`
(Cab603's TECHNICAL 11, 12, 18 "step 3a"-"step 4"); a game's walks of its
own (a light bake) use `walk_node`.
Files: `water.cpp` (Scene::water: the water pass, TECHNICAL 5e), `crt.cpp` (Settings > CRT look, TECHNICAL 5p), `reflect.cpp` (Scene::reflections: the cars' paint, TECHNICAL 5s), `mblur.cpp` (Settings > Motion blur, Scene::motion, TECHNICAL 5t), `wet.cpp` (Scene::wet: the wet road, TECHNICAL 5u), `bloom.cpp` (Settings > Bloom: the glow chain), `scale.cpp` (Settings > 3D resolution, TECHNICAL 5i: the world's targets are `w3` x `h3`, not the output's; the HUD's 3D, priority 3, after them at full size), `ao.cpp` (Settings > Ambient occlusion, TECHNICAL 5j: at "opaque done"; its mask is the glow target's g), `shadow.cpp` (`Scene::shadow`, TECHNICAL 5k: a game's casters from the sun, read in `model.frag`), `hdr.cpp` (Settings > HDR, TECHNICAL 5m: `color_fmt()` 16-bit, never past white: HUD, layers, menus; a new shader holds its alpha to 1), `vk_passes.cpp` (the
Vulkan 1.1 path: render passes in place of dynamic rendering; TECHNICAL 17).

The headless tool is `app::headless` (`src/core/tools/headless.cpp`); a
game's option or per-frame step goes in its `app::HeadlessGame`
(`src/core/app/headless.h`), called in the tool's order (recorded runs stay
byte-equal). Work from `.pic` snapshots (`--from-3d`), not by running the
game to the frame. From a game's folder:

```
build/cab603_headless --frames 3600 --shot 3600 --gpu 496x384 --dump-3d --out out/x --save out/s --no-sound
build/cab603_headless --from-3d out/x/f03600.pic --gpu 496x384 --variants --out out/y   # _vpN alone, _nocull
ffmpeg -pattern_type glob -i 'DIR/f*.png' -vf "scale=248:192,tile=6x5" -frames:v 1 sheet.png
```
Every other command and `M3_*` debug switch: Cab603's skill `video-debug`.

- A `.pic` of another step needs that set's `--data` with `--from-3d` (the board's step).
- Look at a contact sheet (one image) rather than many pictures.
- A study run's numbers go in docs/TECHNICAL, not into the conversation twice.
- Smooth motion is off in headless runs unless `M3_SMOOTH_T` is set and in
  `--unthrottled`: a look fault seen only in the window may be the smoothing
  (`scene_between`), so compare `M3_SMOOTH_T=0.5` shots against plain ones.
- Cab603's PE attract (SINGLE EEPROM) runs frame for frame with MAME up to
  ~3600: the best place to compare a car, wheel or HUD picture.
- Vulkan is not linked: every `vk*` is volk's pointer, loaded in
  `VkRenderer::init` (or from `use_loader`'s custom driver). Look a function
  up through our `vkGetInstanceProcAddr`, never SDL's (TECHNICAL 17 "volk").
- A new per-viewport number: `ViewData` (a uniform buffer), not the push
  constants. An effect that reads the depth goes at "opaque done"
  (`mark_opaque_done`, `pass_break`), its time in a `GpuMark` (TECHNICAL 5h).
- Two frames are in work (TECHNICAL 5l): a buffer the CPU writes each picture goes in
  `VkRenderer::Frame`; before a shared image is freed or a set rewritten, `wait_all`.
  Check with `VK_LAYER_VALIDATE_SYNC=1` and overlapping draws (`M3_DRAW_REPEAT=4 M3_DRAW_NO_READ=1`).
- Never `getenv` in per-frame / per-polygon paths (slow on Windows): read once.
