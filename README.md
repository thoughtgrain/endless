# endless

These are my patches for the Polyend Endless, built on [Polyend's FxPatch SDK](https://github.com/polyend/FxPatchSDK).

| Patch | What it is |
|---|---|
| [`minty/`](minty/) | A creative compressor inspired by the Chase Bliss Clean: feedback compression → limiting → sag on one knob, a dynamic "shifty" EQ, physics wobble, Dusty clipping and dynamic swell. Tuned for synth by default, with a guitar profile as a build flag. |
| [`strata/`](strata/) | A chord generator: turns one note into a 2–6 note chord with 14 parallel chord types plus 6 in-key chords that follow an auto-detected key, inversions, down/up strum, per-note humanising and a freeze pad. Pitch-synchronous shifting keeps synths and bass clean. |
| [`loom/`](loom/) | A generative synth: writes short, evolving sequences in a key you pick, with a different part for each kind of sound (bass groove, keys comping, arpeggio, bells, held pads, melody) over one shared groove and progression. Eight morphable sounds from 2-op FM to virtual analog, eight CHARACTER versions of each, one-press regenerate, tap tempo. |

Each patch folder is a self-contained copy of the SDK, so `cd` into one and run `make` there. You'll need the `arm-none-eabi-` GCC toolchain for the firmware build, plus a desktop `g++` for the host test bench (`make host-test`).

The SDK files in each folder are Polyend's, under their MIT license (see `LICENSE.TXT` in each patch). Minty is an independent project and isn't affiliated with or endorsed by Chase Bliss.
