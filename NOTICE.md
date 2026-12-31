# Notice

esphome-wled-fx is a modified version of [WLED](https://github.com/wled/WLED)
code, ported to run as an ESPHome component. It isn't an official WLED project.

## Copyright

- WLED: Copyright (c) 2016-present Christian Schwinne and individual WLED
  contributors. Licensed under the EUPL v1.2 or later.
- WLED's effects: Copyright (c) 2016 Harm Aldick, adapted from code originally
  licensed under the MIT license.
- WLED's Segment class and 2D functions: Copyright (c) 2022 Blaz Kristan.
- WLED's particle system: Copyright (c) 2024 Damian Schneider (@DedeHai).
- [WLED-MM](https://github.com/MoonModules/WLED-MM): the MoonModules
  contributors. Licensed under the EUPL v1.2 or later, except where an effect
  carries its own notice.
- [FastLED](https://github.com/FastLED/FastLED): Copyright (c) 2013 FastLED.
  Licensed under the MIT license, reproduced in `components/wled_fx/wf_math.h`.

The author of each effect is credited in a comment above that effect. Akemi, the
WLED mascot, is by [Aircoookie](https://github.com/Aircoookie/Akemi).

## Licenses

This repository is distributed under the GNU General Public License, version 3
or later, in [LICENSE](LICENSE). The EUPL v1.2, which WLED is published under, is
in [LICENSES/EUPL-1.2.txt](LICENSES/EUPL-1.2.txt). The Licence section of the
[README](README.md#licence) explains how the two fit together.

## What was changed, and when

Every file below was changed from the original to run on this component's own
canvas and segment. [PORTING.md](PORTING.md) describes the changes. The date is
when the modified file was first added here, and the git history has every change
since. All paths are in `components/wled_fx/`.

| Files | From | Modified |
| --- | --- | --- |
| `wf_effects_1d_a` to `wf_effects_1d_e`, `wf_effects_1d2d`, `wf_effects_2d_a`, `wf_effects_2d_b`, `wf_effects_audio_*`, `wf_effects_particle_*` | WLED 16.0.1 `wled00/FX.cpp` | 2026-09-19 |
| `wf_effects_mm` | WLED-MM `wled00/FX.cpp`, `usermods/usermod_v2_games` | 2026-09-19 |
| `wf_effects.h`, `wf_fx_shared` | WLED 16.0.1 `wled00/FX.cpp`, `FX.h`, `util.cpp` | 2026-09-19 |
| `wf_segment`, `wf_engine` | WLED 16.0.1 `wled00/FX.h`, `FX_fcn.cpp`, `FX_2Dfcn.cpp` | 2026-09-19 |
| `wf_particle` | WLED 16.0.1 `wled00/FXparticleSystem` | 2026-09-19 |
| `wf_color`, `wf_palettes`, `wf_palette_util` | WLED 16.0.1 `wled00/colors`, `palettes.cpp`, `FX_fcn.cpp`, `fastled_slim` | 2026-09-19 |
| `wf_math` | WLED 16.0.1 `wled00/util.cpp`, `wled_math.cpp`, `fastled_slim` | 2026-09-19 |
| `wf_audio`, `wf_audio_core`, `wf_fft` | WLED 16.0.1 `usermods/audioreactive`, `wled00/util.cpp`, `fcn_declare.h`, and WLED-MM `wled00/util.cpp` | 2026-09-19 |
| `wf_font`, `wf_font_access` | WLED 16.0.1 `wled00/src/font` | 2026-09-19 |
| `wf_registry` | WLED 16.0.1 `wled00/util.cpp` | 2026-09-19 |
| `wf_effects_1d_f`, `wf_effects_clock` | WLED main at 40ffb77, `wled00/FX.cpp` | 2026-12-21 |
| `wf_effects_1d_g`, `wf_effects_2d_c` | WLED main at 40ffb77, `usermods/user_fx`, `usermods/PS_Comet` | 2026-12-21 |
