# Contributing

Bug fixes, new effects and docs are all welcome. A small PR that does one thing
gets merged fastest.

## Opening a pull request

1. Branch from `beta` and open the PR against `beta`. `main` only moves for a
   release.
2. Leave "Allow edits by maintainers" on. If `beta` moves and your branch
   conflicts, a maintainer merges `beta` into it for you.
3. CI starts by itself. Your first PR here waits for a maintainer to approve
   the run.

You don't need a panel to contribute. If you did run it on hardware, say which
board and what size.

## Files to leave alone

Two open PRs that both edit one of these will conflict, so a maintainer updates
them when your PR is merged or before a release:

- `CHANGELOG.md`. Put the line you'd want in it in the PR description.
- `docs/effect-costs.json` and `docs/EFFECT-COSTS.md`. CI lists what your change
  moves, and that list doesn't fail your PR.
- `docs/MEMORY.md`. If your change allocates memory, say what, how much and when
  in the PR description.

## What to run

The host simulator needs CMake and a C++ compiler, no ESP32:

```
cmake -S tools/sim -B tools/sim/build -DWLED_FX_SANITIZE=ON
cmake --build tools/sim/build
tools/sim/build/wled_fx_sim --no-images
tools/sim/build/wled_fx_effect_test
```

On Windows, `tools/wsl/wfx.ps1 sweep` does the same through WSL. CI runs the
rest: every effect from 1x1 up to 256x64, the config tests and the ESPHome
builds.

If you change what an existing effect draws, the golden frame check fails. Say
in the PR which effects changed and why.

## Effects

[PORTING.md](PORTING.md) covers how a WLED effect is moved over: what to copy as
is, the file layout, the metadata string and the traps. Three rules matter most:

- Keep the upstream code and its credits. If you draw something differently from
  WLED, add it to the deviations in PORTING.md.
- Allocate nothing after an effect's first frame.
- Don't rename or remove an effect, and add palettes at the end of the list.
  Configs depend on both.

Say where an effect came from and what license it has.
