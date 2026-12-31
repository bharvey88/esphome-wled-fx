# Changelog

## The version promise

wled-fx uses semantic versioning for what another component or a lambda can
rely on, and keeps to it from 0.7.0 on even though it is below 1.0:

- **Patch** (0.7.x): fixes only. Nothing below changes.
- **Minor** (0.x.0, and x.0 after 1.0): may add calls to
  `components/wled_fx/api.h` and raises `WLED_FX_API_LEVEL` when it does. It
  never removes, renames or changes the meaning of a call in `api.h`, never
  renames or removes an effect, and never renames, removes or reorders a
  palette. It may add effects, and may add palettes after the last one.
- **Major**: anything may move, and its entry here lists every change to
  `api.h`, to the effect names and to the palette names and order.

What the promise covers: `api.h`, the effect names (`tools/sim/expected_effects.txt`)
and the palette names in ID order (`tools/sim/expected_palettes.txt`). Both
lists were read out of WLED's source, and CI fails when the registry stops
matching them. What it does not cover: everything outside the `api` namespace
(`Engine`, `Segment`, `EffectRegistry`, the controller's own members), an
effect's index, which depends on the build's `effects:` list, and how an
effect looks, which follows upstream WLED.

## 0.8.0 (unreleased)

- Fifteen effects, 238 in all: Xmas Twinkle, Morse Code, Analog Clock 2D,
  Diffusion Fire, Lava Lamp, Magma, Perlinscape, Ants, Dissolve Plus, Spinning
  Wheel, Jack-o-Lantern, PS Comet, Blurz Plus, Pong and 3D Cube. They come from
  WLED after 16.0.1, its `user_fx` and `PS_Comet` usermods, and WLED-MM and its
  games usermod. A config with no `effects:` list builds them in and grows by
  their flash.
- `time_id:` names the clock Analog Clock 2D reads. Without it the effect is
  left out of the build, and naming it is a configuration error.
- The Fireworks palette, from WLED (#5910), at ID 72. No other palette changes
  its ID. Paintbrush now defaults to Party, which is what it already drew.
- On an `addressable_light` display the frame goes straight into the light,
  not through the display's own buffer: 1,342 us a frame instead of 2,598 us
  on a 35x25 matrix. A display with a `lambda:`, `pages:` or
  `show_test_card: true` keeps the old path. This needs ESPHome 2027.1.0,
  the first whose `addressable_light` takes `update_interval: never`.
- Restored missing author credits, and added the EUPL text and a `NOTICE.md`
  listing the files that came from WLED.

## 0.7.2 (2026-12-30)

- Drift no longer falls apart on a panel that stays on. Its dots used to
  collapse to a line over a few hours, and only a restart brought them back.
  It now draws the same after weeks as after a restart.

## 0.7.1 (2026-12-22)

- Less static internal RAM: a display build holds 608 B less than 0.7.0 and
  40 B less than 0.6.2 (Game Day Scoreboard's Waveshare build, ESPHome
  2026.11.3, read from the ELF). Three tables now exist only when a config
  uses them:
  - The output gamma table (256 B) is made at setup only when
    `gamma_correct` is not 1.0, in PSRAM first. At 1.0 it was the identity.
  - The custom palette table (192 B) is made by the first
    `set_custom_palette()`, in PSRAM first.
  - The second canvas and segment a crossfade uses (168 B) are made at setup
    only when `transition:` is above 0, in internal RAM, since either
    pair can hold the running effect.
  Nothing read per pixel moved, and no effect draws anything different.
- The random palette's two tables (108 B) and the one-shot state (48 B) are
  made by `Engine::init()` in PSRAM first, rather than held in the
  component's static RAM. `Engine::play_once()` before setup now returns false.
- Fixed four crashes. With a nonzero `update_interval`, none of them is
  reachable at 64x64 or 128x64:
  - `update_interval: 0ms` divided by zero in the frame pacing. It is now
    refused, with 1 ms the floor.
  - A particle effect that could not fit its system (a 2x2 matrix, the audio
    GEQ particle effect under 48 pixels, or a build without PSRAM over the
    scratch cap) read the previous effect's scratch as a particle system on
    its second frame. It now frees that block and falls back to a solid colour.
  - Snow Fall put its column list at an odd address on sizes such as 10x10
    and 30x30, which traps on ESP32.
  - Large particles with wrap on a matrix or strip narrower than the particle
    (5 px or under on a matrix, under 10 px on a strip) wrote outside the
    canvas.
- Rounder circles in Blobs, from WLED (#5798): a blob of radius 2 or more no
  longer has a single pixel sticking out on each side. No other effect changes.
- No more black pixels in effects drawn as rings from the corner (the arc
  mapping), from WLED (#4994): 4 pixels on a 64x64 panel and 15 on 128x64 were
  never drawn. This is the default for nine sound effects on a matrix:
  Freqwave, Waterfall, DJ Light, Gravcenter, Gravimeter, Matripix, Noisefire,
  Noisemeter and Pixelwave.

## 0.7.0 (2026-12-21)

- Named controls: `controls: true` on an entry or light effect that pins one
  effect builds one entity per control that effect uses, named as WLED names
  it (Matrix gets Effect speed, Spawning rate, Trail, Custom color, Spawn and
  Trail), instead of the generic Speed, Intensity, Custom 1 to 3 and Check 1
  to 3. A mapping form renames, hides or adjusts one control. A build without
  `controls:` pays 440 B of flash and 24 B of RAM. `docs/NAMED-CONTROLS-REVIEW.md`.
- `restore_value: true` on the generic `number:` and `select:` platforms, off
  by default. Only a value set through the entity is stored. A select stores a
  hash of the option's name, not its position, so editing `effects:` no
  longer brings back a different effect; a name that is gone leaves the
  configured one. This applies to the named controls' palette too.
- Fixed: on ESPHome 2026.11.0 and later the microphone callback copied every
  16 ms block into a new vector, a heap allocation about sixty times a second
  while audio ran. It now takes `microphone::AudioCapture`. CI checks that no
  effect allocates on any frame after the first, and `docs/MEMORY.md` lists
  every allocation the component makes, its size and where it lives.
- On ESPHome 2026.11.0 and later the effect and palette selects point at
  their option lists instead of copying them into internal RAM: the palette
  list is the table in flash until a custom palette is set (288 B), and the
  effect list sits in the name arena, PSRAM first (4 B an effect).
- WLED's fix for `color_fade()` (#5897): a fading channel could get brighter
  by one step, and a dim dominant channel could drop to black. Colortwinkles,
  DNA Spiral, GEQ 3D and Popcorn (audio) look slightly different from v0.6.2.
- `docs/EFFECT-COSTS.md`: what each effect costs in flash, host render time
  and panel fps, from `docs/effect-costs.json`. CI fails when an effect's
  flash moves past max(32 B, 3 percent) without the table moving with it.
- The examples encrypt OTA (`encryption: key:`) instead of setting a
  password; that needs ESPHome 2026.9.0, so on an older release keep
  `password:`. The two strip examples the floor does not build use
  `channel_colors:` (ESPHome 2026.8.0), which replaces `rgb_order:`.
- The hardware test's profile run times each effect with its own palette, so
  its numbers no longer depend on the effect before it. CI builds on ESPHome
  2026.11.3.
- WLED's new options from after 16.0.1: Meteor gets "# of Meteors" (1 to 8,
  spread along the strip) and Slow (#5758), and PS Hourglass at intensity 0
  becomes a fill mode, the strip starting empty and filling from one end
  (#5890). At their defaults both look as before.
- PacMan keeps moving when `millis()` wraps after 49.7 days; it stopped on
  every wrap, in WLED too. Crazy Bees, Ghost Rider and PacMan join the wrap
  test. See PORTING.md, 42.
- Effects keep going when `millis()` wraps after 49.7 days: WLED's fixes
  from after 16.0.1 (#5922, #5906) in Android, Chase Flash, Chase Flash Rnd,
  Scanner, Tetrix, Halloween Eyes, PS Hourglass, PS Springy, Spaceships,
  Blobs and Scrolling Text, and the same for "* Random Cycle". Frames away
  from the wrap are unchanged. See PORTING.md, 39.
- WLED's fixes for Stream (#5739), which jumped ahead after 27 minutes at
  full speed, and Gravimeter (#5893), which went almost black when the
  sound got loud. Gravimeter looks different from v0.6.2 at high volume,
  on purpose; see PORTING.md, 41.
- WLED's fixes for large panels from after 16.0.1 (#5908): Colored Bursts
  and Rotozoomer use the whole panel from 128 columns up, Polar Lights,
  Sun Radiation and Metaballs scale to the panel, Crazy Bees works in 16
  bits with up to 8 bees, GEQ keeps its peaks on the panel. Plasma Ball
  takes WLED's rework (#5907). These effects look different from v0.6.2,
  on purpose; see PORTING.md, 40.
- `transform:` on the light effect (`swap_xy`, `mirror_x`, `mirror_y`): a
  matrix wired as one strip can now start in any corner and run along the
  columns, the eight layouts WLED's 2D settings describe, with or without
  `serpentine`. Without it nothing changes.
- `api.h`, the stated C++ surface: effects by name and index, the offered
  check, display names, palettes by name and ID, the per-effect controls with
  set, get and unpin, the colour slots and which of them an effect uses, and
  the profiler. `WLED_FX_API_LEVEL` is 1. `wled_fx.h` includes it, so a lambda
  needs no `includes:`. No flash or RAM cost; see the pull request for the
  measured build.
- This changelog and the promise above.
- Starting and stopping a display front end: `autostart: false` keeps the
  loop parked from boot, `wled_fx.start` / `wled_fx.stop` (and `start()`,
  `stop()`, `running()` in `api.h`) start and stop it, and `on_start` /
  `on_stop` run on each change. Start restarts the effect at its first frame
  and resets the frame clock and the profiler. `loop_interval` now applies
  only while the effect runs and stop puts the old interval back;
  `loop_interval: never` still leaves it alone throughout.
- `api.h` level 2: `reset_control()` puts one control back to the running
  effect's default now. For the palette that is the effect's own `pal=`, or
  Default when it names none. `effect_uses_background_slot()` says whether the
  running effect draws a background with colour 2.
- CI: `wled_fx_api_test` compiles and runs a copy of the Game Day Scoreboard
  firmware's calls written against `api.h`, and checks the effect and palette
  names against WLED 16.0.1's. `examples/m1-hub75-api.yaml` makes the same
  calls from an ESPHome lambda, in the compile matrix.
- The LVGL layer, a third front end: an entry with an `lvgl:` block draws
  into an LVGL canvas (one it creates on a page, or an existing `canvas`
  widget) while LVGL keeps the display. `blend: under` or `over`, `opacity`
  and `max_brightness`; no frame buffer of its own; nothing rendered while the
  canvas is hidden, off its page or stopped. `api.h` level 3: `api::Layer`,
  `canvas()`, `set_opacity()`, `apply_z_order()`, and `set_max_brightness()`,
  which a display front end takes too. `examples/m1-hub75-lvgl-layer.yaml`.
- 128x128 (four 64x64 panels) and 256x64 (two 128x64 panels side by side)
  are supported sizes, with `examples/hub75-128x128.yaml` and
  `examples/hub75-256x64.yaml` in the compile matrix and what every buffer
  costs at those sizes in `docs/MEMORY.md`. No panel of either size has been
  on the bench.
- Fixed: Crazy Bees at 256 columns or rows put every bee in column 0, and
  PS Galaxy's starfield could overflow 32 bits at full speed from 128
  columns up (caught at 256x64). Nothing else changes at any size WLED
  itself supports (PORTING.md, deviation 38).
- CI: the large-geometry simulator job runs under ASan and UBSan, one job a
  size, and adds 128x128; undefined behaviour now fails the run instead of
  printing a report. `docs/EFFECT-COSTS.md` has host columns for 128x128 and
  256x64.
- `render_scale: 2` (or 4) on a display or an LVGL layer renders the effect
  at half (or a quarter) of the output's size each way and draws each canvas
  pixel as a 2x2 (or 4x4) block, which is WLED's segment grouping applied at
  the output. `mirror: x`, `y` or `both` renders half the output on that axis
  and reflects it into the other half, as WLED's segment mirror does. The
  canvas, a crossfade's second canvas and the effect scratch shrink with the
  render size. The dither still follows each output pixel's own position, and
  the power estimate counts every output pixel. Both default to the output's
  own size, written exactly as before.
- Custom palettes: up to four gradients built from 2 to 18 colours, listed as
  `Team` to `Team 4` with WLED's custom palette IDs 200 to 197, built once
  when set exactly as WLED builds a palette file with the same stops.
  `custom_palettes:` sets them from YAML, `wled_fx.set_custom_palette` at
  runtime, and `api.h` level 3 adds `set_custom_palette()`,
  `set_custom_palette_colors()`, `clear_custom_palette()` and
  `custom_palette_id()`. A build that sets none lists the same 72 palettes.
  The simulator takes `--team RRGGBB,RRGGBB`.
- `wled_fx_render`, a static library with a C header
  (`tools/sim/render/wled_fx_render.h`) that renders an effect on the host into
  a buffer, RGB888 or RGB565, for another program to link; its frames are the
  gallery's. `tools/compare_tags.py` lists the effects that draw differently
  between two git refs.
- Frame pacing, on the display front end, the light effect and the LVGL layer.
  `skip_late_frames: true` drops the deadlines a slow frame ran over instead
  of rendering the next frame straight after it. `render_limit` turns on a
  runaway guard: an effect over the limit for `render_limit_frames` frames in
  a row (5) is logged once and replaced by the first effect offered.
  `wled_fx.set_throttle` renders one frame in `divisor` until set back to 1.
  A `skipped_frames` sensor type counts deadlines that passed without a frame.
  All of it is off unless set. `api.h` level 3 adds `set_throttle()`,
  `throttle()` and `skipped_frames()`.
- One-shot playback: `wled_fx.play_once` plays one effect for a set time, with
  its own palette and controls, an optional fade in and fade out and
  `until_dark` for a particle burst, then puts back the effect, palette,
  controls and pins that were there before, and runs `on_done`. A stopped
  display or layer is started for it and stopped after. The same in `api.h`
  at level 3: `OneShot`, `one_shot()`, `set_one_shot_control()`,
  `play_once()`, `one_shot_active()` and `end_one_shot()`. Nothing allocates
  after the first one; the fades ride the brightness table, which is rebuilt
  only when the level changes.
- Crossfades: `transition:` on a `wled_fx` entry or light effect fades from
  one effect to the next, both animating, instead of cutting. 0, the default,
  is the behaviour before this and allocates nothing. Above 0 a second canvas
  is allocated once at setup, in PSRAM first (32 KB at 128x64). In `api.h`:
  `set_transition_ms()`, `transition_ms()`, `can_transition()` and
  `in_transition()`.
- RGB565 output is dithered: a 4x4 ordered dither on the way from 8 bits to
  five (six for green), so dark values light a share of the pixels instead of
  all going black. On by default wherever the output is RGB565, an LVGL layer
  or a hub75 display in an LVGL build; `dither: false` turns it off, and
  RGB888 output refuses it. `api.h` level 3 gains `set_dither()` and
  `dither()`. This is the one default in this release that changes what a
  panel shows.
- A power estimate on a display front end and an LVGL layer: the frame's
  channels summed as they are converted, as a share of full white.
  `api::power()` and `api::power_demand()`, and a `type: power` sensor that
  publishes the mean over its interval. An optional `max_power` caps it,
  scaling a frame over the cap down the way WLED's automatic brightness
  limiter does; no cap unless it is set. `api.h` level 3 gains `power()`,
  `power_demand()`, `set_max_power()` and `max_power()`.
- The ESPHome window, written down and enforced: 2026.3.0 or newer, and
  2026.5.0 for the LVGL layer and the audio source. An older release is
  refused by config validation with a message that names the release needed,
  where it used to fail on a keyword, an import or a missing header. CI builds
  the examples on each floor, the current beta and ESPHome's dev branch, on
  every pull request and weekly. README "ESPHome versions".

## 0.6.2 (2026-11-20)

- ESPHome 2026.11.0 and on: no `ColorOrder` argument to `draw_pixels_at()`,
  and 24 bit frames are written as B, G, R, which that release expects.

## 0.6.1 (2026-11-20)

- Rain's speed slows it down on a matrix, as on WLED.

## 0.6.0 (2026-10-28)

- A hub75 display in a build with LVGL gets RGB565 frames, which is the only
  format that driver accepts there.
- Config validation errors point at the entry that caused them.

## 0.5.0 (2026-09-21)

- Performance: the engine builds for speed (`optimize:`), the canvas goes in
  the memory the effects use most (`canvas_memory:`), the frame buffer takes a
  faster path to the panel, and the frame deadline no longer lands on the
  wrong loop tick (`loop_interval:`).
- Golden frame hashes in CI, so a speed change cannot move a pixel unnoticed.
- A light-only configuration can set `optimize` and `canvas_memory`.

## 0.4.1 (2026-09-20)

- The random palette arrives before the next one is drawn; the colour 1 light
  starts on the engine's amber; all 72 palettes swept against a WLED device.

## 0.4.0 (2026-09-20)

- Palette Default means the effect's own declared palette, as on WLED; the
  panel gets what WLED sends it; upstream's random draw kept.
- Round 2 of the comparison against a real WLED 16.0.1 device.

## 0.3.1 (2026-09-20)

- WLED's real gamma tables, WLED's effect scratch budget, and a simulated
  sound with a beat.
- Round 1 of the comparison against a real WLED device, and its fixes pinned
  by tests.

## 0.3.0 (2026-09-20)

- **Breaking:** an output offers only the effects it can run. A matrix hides
  the 1D-only effects unless `include_1d_effects: true`; see README
  "Upgrading from 0.2.x".
- Red and blue no longer swapped on displays other than hub75; WLED's default
  colour; two `wled_fx` entries in one build.

## 0.2.0 (2026-09-20)

- Control labels read from each effect's metadata and published as text
  sensors; colour inputs on the display front end; render and output time as
  sensors; a control can belong to the effect it was set on.

## 0.1.2 (2026-09-20)

- Hardware-test firmwares onboard over an access point.

## 0.1.1 (2026-09-19)

- 23 ms default update interval; the effect gallery; the hardware test harness.

## 0.1.0 (2026-09-19)

- First release: 214 of WLED 16.0.1's 216 effects and the nine WLED-MM
  exclusives, the particle system, audio input, light and display front ends,
  and the host simulator.
