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

## Updating an effect from its original

`fx.config.mjs` says which files a port was made from (`basedOn`) and at which
commit (`portedFrom`). Some are compiled as they are (`sources`, `include` and
`#include`s under `upstream/`); the rest was copied and changed, or rewritten.

1. In `upstream/<repo>`: `git fetch --unshallow` (once), then check out the new commit.
2. `git diff <portedFrom> HEAD -- <basedOn...>`. Nothing there: only the pin moves.
3. Carry what changed into the copied code. New parameters go in `def.js` and
   `editor.js`. The effect's README lists what differs on purpose; keep that.
   Rerun a `make-data` or `generate` script where there is one.
4. Set `portedFrom` in every effect of that repo, rebuild them, run both checks, vendor, and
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
