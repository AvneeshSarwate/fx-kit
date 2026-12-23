# fx-kit

Open-source audio effects as WebAssembly AudioWorklets with editors, and what
the ports share, so that each is only its DSP,
a table of parameters, and a layout. No bundler, no framework, no per-port npm
packages. `effects/dub-delay` is the smallest complete example.

- `kit/` is shipped once beside the effects: `FxNode` (the audio node), its
  worklet, the worker that builds instances off the audio thread, and the
  editor's controls (`fx-editor.js`).
- `include/fx_api.hpp` is what an effect's C++ includes.
- `tools/build.mjs` compiles, packages into `out/<name>/` and checks;
  `tools/check.mjs` is the check in Node, `tools/browser-check.mjs` the one in
  Chrome; `tools/serve.mjs` serves a page to try the effects by ear.

- `effects/<name>/` are the ports; `effects/_*` is code some of them share.
- `upstream/` holds the original projects as submodules, never edited. Clone
  without them and fetch what you build:
  `git submodule update --init upstream/chow-tape` (`upstream/surge` is large).

Each effect keeps its original's licence (`license` in its config, copied into
its package). As most are GPL-3.0, so is the whole.

    node tools/build.mjs tape           # or several names, or all
    node tools/serve.mjs                # try them on a page
    node tools/vendor.mjs ../../avTools/packages/fx tape

## Where the effects come from

Every effect is a port of someone else's work; the credit is theirs. These are
the original projects and the exact commits the ports were built from.

<!-- sources: made by tools/sources.mjs -->
| Effect | Original | Built from | Licence |
|---|---|---|---|
| [Airwindows](effects/airwindows) | [baconpaul/airwin2rack](https://github.com/baconpaul/airwin2rack) | [`5f121f3`](https://github.com/baconpaul/airwin2rack/tree/5f121f31dff3d8a47d3def65b463ca46ff270e3e) | MIT |
| [Delay Matrix](effects/delay-matrix) | [Chowdhury-DSP/ChowMatrix](https://github.com/Chowdhury-DSP/ChowMatrix) | [`40d8e0e`](https://github.com/Chowdhury-DSP/ChowMatrix/tree/40d8e0ef1f752a6843099ff3dfc3d99132b332eb) | GPL-3.0-or-later |
| [Analog Phaser](effects/phaser) | [jatinchowdhury18/ChowPhaser](https://github.com/jatinchowdhury18/ChowPhaser) | [`31eac4d`](https://github.com/jatinchowdhury18/ChowPhaser/tree/31eac4df747e9a778a6efe53d461f526343cb61d) | BSD-3-Clause |
| [Tape](effects/tape) | [jatinchowdhury18/AnalogTapeModel](https://github.com/jatinchowdhury18/AnalogTapeModel) | [`604372e`](https://github.com/jatinchowdhury18/AnalogTapeModel/tree/604372e4ffd9690c3e283362e4598cb43edbb475) | GPL-3.0 |
| [Cloud Reverb](effects/cloud-reverb) | [GhostNoteAudio/CloudSeedCore](https://github.com/GhostNoteAudio/CloudSeedCore) | [`deb21de`](https://github.com/GhostNoteAudio/CloudSeedCore/tree/deb21ded9eb7dad9b3ff94ce1ba96a963716594e) | MIT |
| [Bus Compressor](effects/bus-compressor) | [p-hlp/CTAGDRC](https://github.com/p-hlp/CTAGDRC) | [`c113ccc`](https://github.com/p-hlp/CTAGDRC/tree/c113ccc5bece0cec8e5e051d32fe6fe6a61a73e5) | GPL-3.0-or-later |
| [Hall Reverb](effects/hall), [Room Reverb](effects/room) | [michaelwillis/dragonfly-reverb](https://github.com/michaelwillis/dragonfly-reverb) | [`faf0322`](https://github.com/michaelwillis/dragonfly-reverb/tree/faf0322e8d3d44cdf998e19a037aacba25231dcc) | GPL-3.0-or-later |
| [Bucket Brigade Delay](effects/bbd-delay), [Ensemble Chorus](effects/ensemble) | [jpcima/ensemble-chorus](https://github.com/jpcima/ensemble-chorus) | [`59baeb8`](https://github.com/jpcima/ensemble-chorus/tree/59baeb86b8851f521bc8162e22e3f15061662cc3) | MIT, BSL-1.0 AND MIT |
| [Passive EQ](effects/passive-eq) | [ABSounds/EQP-WDF-1A](https://github.com/ABSounds/EQP-WDF-1A) | [`fb3d733`](https://github.com/ABSounds/EQP-WDF-1A/tree/fb3d733e04fe65e73fa87843ea61fca103a0a5d7) | GPL-3.0-or-later |
| [Tremolo](effects/tremolo), [Tube Amp](effects/tube-amp), [Vibe](effects/vibe) | [brummer10/guitarix](https://github.com/brummer10/guitarix) | [`c184796`](https://github.com/brummer10/guitarix/tree/c18479644306d148985196336f1c291bcfaac632) | GPL-3.0-or-later |
| [Eighties Chorus](effects/juno-chorus) | [kayrockscreenprinting/ultramaster_kr106](https://github.com/kayrockscreenprinting/ultramaster_kr106) | [`bc15cae`](https://github.com/kayrockscreenprinting/ultramaster_kr106/tree/bc15caee5843ab238a25d0969e68d57db2b1615f) | GPL-3.0-or-later |
| [Dub Delay](effects/dub-delay) | [mod-audio/mda-lv2](https://github.com/mod-audio/mda-lv2) | [`b2df88c`](https://github.com/mod-audio/mda-lv2/tree/b2df88cb28540856b7ec7d0210809efd7ca6bcd7) | GPL-3.0-or-later |
| [Multiband Compressor](effects/multiband-compressor) | [JoepVanlier/JSFX](https://github.com/JoepVanlier/JSFX) | [`c1c98b5`](https://github.com/JoepVanlier/JSFX/tree/c1c98b5f5f505238ac4d21ee43f32daf6b885527) | MIT |
| [Rotary Speaker](effects/rotary) | [pantherb/setBfree](https://github.com/pantherb/setBfree) | [`39a2106`](https://github.com/pantherb/setBfree/tree/39a2106444ed253912ccae10ee0e2ec1476f5863) | GPL-2.0-or-later |
| [Character Compressor](effects/character-compressor) | [mzuther/Squeezer](https://github.com/mzuther/Squeezer) | [`632f2bb`](https://github.com/mzuther/Squeezer/tree/632f2bb96c2e5135d28573b8697ccedbc06aa16c) | GPL-3.0-or-later |
| [Flanger](effects/surge-flanger), [Phaser](effects/surge-phaser) | [surge-synthesizer/sst-effects](https://github.com/surge-synthesizer/sst-effects) | [`13c4827`](https://github.com/surge-synthesizer/sst-effects/tree/13c48279948c7942be738baa4fa63c9576933709) | GPL-3.0-or-later |
| [Spring Reverb](effects/spring) | [surge-synthesizer/surge](https://github.com/surge-synthesizer/surge) | [`d333d63`](https://github.com/surge-synthesizer/surge/tree/d333d637b74ed76c4b69ae8789136d240ed07c11) | GPL-3.0-or-later |
| [Plate](effects/plate) | [ValleyAudio/ValleyRackFree](https://github.com/ValleyAudio/ValleyRackFree) | [`86f02e4`](https://github.com/ValleyAudio/ValleyRackFree/tree/86f02e431136a7f5c96a872b99b7115b7e133e05) | GPL-3.0-or-later |
| [Flanger](effects/surge-flanger), [Phaser](effects/surge-phaser) | [fmtlib/fmt](https://github.com/fmtlib/fmt) | [`407c905`](https://github.com/fmtlib/fmt/tree/407c905e45ad75fc29bf0f9bb7c5c2fd3475976f) |  |
| [Spring Reverb](effects/spring), [Flanger](effects/surge-flanger), [Phaser](effects/surge-phaser) | [simd-everywhere/simde](https://github.com/simd-everywhere/simde) | [`60a3a24`](https://github.com/simd-everywhere/simde/tree/60a3a24462d5c074f669ed8b39c85f5b1128108f) |  |
| [Spring Reverb](effects/spring), [Flanger](effects/surge-flanger), [Phaser](effects/surge-phaser) | [surge-synthesizer/sst-basic-blocks](https://github.com/surge-synthesizer/sst-basic-blocks) | [`f38d621`](https://github.com/surge-synthesizer/sst-basic-blocks/tree/f38d62115e3a825d379f7e78faf69a8619f59357) |  |
| [Flanger](effects/surge-flanger), [Phaser](effects/surge-phaser) | [surge-synthesizer/sst-filters](https://github.com/surge-synthesizer/sst-filters) | [`87a171b`](https://github.com/surge-synthesizer/sst-filters/tree/87a171bcba52c014850848a29174a54f0adc6606) |  |
<!-- /sources -->

## Updating an effect from its original

`fx.config.mjs` says which files a port was made from (`basedOn`) and at which
commit (`portedFrom`). Some are compiled as they are (`sources`, `include` and
`#include`s under `upstream/`); the rest was copied and changed, or rewritten.

1. In `upstream/<repo>`: `git fetch --unshallow` (once), then check out the new commit.
2. `git diff <portedFrom> HEAD -- <basedOn...>`. Nothing there: only the pin moves.
3. Carry what changed into the copied code. New parameters go in `def.js` and
   `editor.js`. The effect's README lists what differs on purpose; keep that.
   Rerun a `make-data` or `generate` script where there is one.
4. Set `portedFrom` in every effect of that repo, run `node tools/sources.mjs`, rebuild them, run both checks, vendor, and
   commit the submodule with the change.

## A port

A folder `effects/<name>/` (kebab-case, the same as DEF.name):

| file | |
|---|---|
| `<effect>.cpp` | a class as described at the top of `fx_api.hpp`, and `FX_EXPORT(Class);` |
| `def.js` | `DEF`, `PRESETS`, and if used `METERS` (names) and `encodeData` |
| `editor.js` | `export const register<Name>Editor = () => defineFxEditor("<effect>-editor", {...})` |
| `fx.config.mjs` | `sources`, `license` (path), `upstream` (its folder), `portedFrom`, `basedOn`; optional `libs` (from `upstream/lib`), `include`, `define`, `flags`, `cxxflags`, `ldflags`, `std`, `cStd`, `files`, `initialMemory` |
| `README.md` | what it is, credit, licence, and how it differs from the original |

    node tools/build.mjs <name>
    python3 tools/slot.py browser 1 -- node tools/browser-check.mjs <name>

### The DSP

- Parameters arrive in the units the user sees (Hz, ms, dB; `"%"` is 0 to 1).
  The id of `{ key: "time" }` is `fx::P::time`. All state is in the object: no
  mutable statics.
- `process` gets 1 to 128 samples (128 in practice), stereo, in not the same
  memory as out. Nothing that depends on the block size: control-rate work
  needs its own counter.
- No allocation, locks, threads, files or exceptions once constructed.
  Allocate for the worst case in the constructor, at whatever sample rate is
  given (44.1 to 96 kHz at least).
- The object is built in a worker, then its whole memory is copied to every
  new node: slow set-up is fine there, big buffers cost memory and time in
  every node. A few MB is good; above 20 MB needs a reason.
- Wasm has no flush-to-zero. Use `fx::flush` on feedback state.
- 128-bit SIMD is on (`wasm_simd128.h`, or simde/SSE with
  `flags: ["-msse2"]` through Emscripten's headers). `long double` is
  software and very slow; do not use it.
- Smooth what clicks (`fx::Smooth`), if the original does not.
- `reset` must leave silence and settled smoothers.
- An effect with `sidechain: true` has a switch `external` (0 by default), which
  the host turns on when something is connected.
- Structured state (a graph, say) goes as bytes: `encodeData(data)` in def.js
  makes a Uint8Array, `message` in C++ reads it. The editor holds it as
  `ui.data`, starts from `initialData`, and changes it with `ui.editData`.

### The editor

`layout(ui)` returns rows of panels, made with `ui.knob`, `box`, `fader`,
`menu`, `toggle`, `segments`, `momentary`, `canvas`, `response`, `meter`,
`text`, `panel`, `row`, `column`; read `kit/fx-editor.js` for their options.
Dense, dark and quiet, one accent colour, in the order the signal flows; about
600 to 1000 px wide and no taller than it must be. Every parameter is
reachable. A picture only where it tells something the knobs do not. No
upstream artwork, logos or fonts, and no brand names of hardware: call things
what they do, credit the authors in `credit` and the README.

### Checks

`check.mjs` runs every parameter to both ends, all presets, random moves, 44.1
to 96 kHz, silence after sound (denormals) and reset, and prints CPU use.
"PROBLEM" lines fail it; "note" lines are to be understood, not necessarily
fixed. `python3 tools/slot.py` keeps all the builds on the machine together
within four compilers and one browser, and stops when less than 100 GB of disk
are free.
