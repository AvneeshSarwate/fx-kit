// Every algorithm at all-0, default, all-1 and three random settings: is the output
// finite and of a sane level, what does it cost, and is it what the original gives?
//
//   node tools/build.mjs airwindows && node effects/airwindows/test.mjs       (needs a native clang++)
import { execFileSync } from "node:child_process";
import { mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { ALGORITHMS } from "./algorithms.js";
import { SLOTS, valuesFor } from "./def.js";

const here = dirname(fileURLToPath(import.meta.url));
process.argv[2] = "airwindows";
const { make, music, measure } = await import(resolve(here, "../../tools/check.mjs"));

const folder = mkdtempSync(`${tmpdir()}/airwindows-`);
execFileSync("node", [`${here}/generate/make.mjs`, "--probe", folder], { stdio: "inherit" });

const next = (s) => (Math.imul(s, 1664525) + 1013904223) >>> 0;
let state = 7;
const random = () => (state = next(state)) / 2 ** 32;
const rate = 44100;
const blocks = Math.ceil((1.5 * rate) / 128);
const source = music(rate);
const input = new Float32Array(blocks * 256);
for (let i = 0; i < blocks * 128; i += 1) input.set(source(i), 2 * i);
const same = (i) => [input[2 * i], input[2 * i + 1]];
const db = (x) => (x > 0 ? (20 * Math.log10(x)).toFixed(1) : "-inf");

const rows = [];
let failed = 0;
for (const [index, { id, params }] of ALGORITHMS.entries()) {
  const all = (f) => ({ ...valuesFor(index), ...Object.fromEntries(params.map((p, i) => [SLOTS[i], f(p)])) });
  const settings = { zero: all(() => 0), default: valuesFor(index), one: all(() => 1) };
  for (const n of [1, 2, 3]) settings[`random ${n}`] = all(random);
  const row = { id, cpu: 0, quiet: 0, differs: 0, levels: "" };
  for (const [name, values] of Object.entries(settings)) {
    const fx = await make(rate, { values }, 1);
    const { out, cpu } = fx.run(blocks, same);
    const m = measure(out);
    const after = fx.run(4 * blocks, null);
    const late = fx.run(blocks, null);
    const expected = new Float32Array(new Uint8Array(execFileSync(`${folder}/probe`, ["run", id, String(rate), String(next(1)), params.map((_, i) => values[SLOTS[i]]).join()],
      { input: Buffer.from(input.buffer), maxBuffer: 2 ** 28 })).buffer);
    let difference = 0;
    for (let i = 0; i < blocks * 128; i += 1) difference = Math.max(difference, Math.abs(out[0][i] - expected[2 * i]), Math.abs(out[1][i] - expected[2 * i + 1]));
    row.cpu = Math.max(row.cpu, cpu);
    row.quiet = Math.max(row.quiet, late.cpu);
    const relative = difference / Math.max(m.peak, 1e-3);
    if (relative > row.differs) [row.differs, row.at] = [relative, name];
    row.levels += ` ${name}: ${db(m.rms)}/${db(m.peak)}`;
    if (m.bad >= 0 || measure(after.out).bad >= 0) { failed += 1; row.levels += " NOT A NUMBER"; }
    if (m.peak > 30) row.levels += " (LOUD)";
  }
  rows.push(row);
}
rmSync(folder, { recursive: true });
console.log("algorithm: most CPU with sound, with silence (% of a core, 44.1 kHz); largest difference from the original, of the peak; rms/peak in dB");
for (const r of rows) console.log(`${r.id}: ${r.cpu.toFixed(2)} ${r.quiet.toFixed(2)}; ${r.differs.toExponential(1)}${r.differs > 1e-4 ? ` at ${r.at}` : ""};${r.levels}`);
const heavy = rows.toSorted((a, b) => b.cpu - a.cpu).slice(0, 3);
console.log(`heaviest: ${heavy.map((r) => `${r.id} ${r.cpu.toFixed(1)} %`).join(", ")}`);
console.log(failed ? `${failed} settings gave something that is not a number` : "all finite");
process.exit(failed ? 1 : 0);
