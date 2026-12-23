// Runs a built effect in Node and looks for trouble:  node fx-kit/tools/check.mjs <name>
import { readFileSync } from "node:fs";
import { dirname, resolve } from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";
import { start } from "../kit/fx-wasm.js";
import { fromUnit, fullValues, held, textOf, parseTyped } from "../kit/fx-values.js";

const kit = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const name = process.argv[2];
const { DEF, PRESETS, encodeData } = await import(pathToFileURL(`${kit}/out/${name}/def.js`));
const bytes = readFileSync(`${kit}/out/${name}/${name}.wasm`);
const problems = [];
const notes = [];
const BLOCK = 128;

export async function make(sampleRate, state = {}, seed = 1) {
  const wasm = await start(bytes);
  wasm._initialize?.();
  const t = performance.now();
  const h = wasm.fx_create(sampleRate);
  const fx = {
    wasm, h, sampleRate, took: performance.now() - t,
    set(values) {
      for (const [key, v] of Object.entries(values)) wasm.fx_set(h, DEF.params.findIndex((p) => p.key === key), v);
      wasm.fx_set_done(h);
    },
    data(data) {
      const b = encodeData(data);
      const at = wasm.fx_bytes(h, b.length);
      new Uint8Array(wasm.memory.buffer).set(b, at);
      wasm.fx_message(h, b.length);
    },
    /** `source(i)` gives [left, right]; gives what came out, and the time it took. */
    run(blocks, source, each) {
      const out = [new Float32Array(blocks * BLOCK), new Float32Array(blocks * BLOCK)];
      let i = 0, slowest = 0, spent = 0;
      for (let b = 0; b < blocks; b += 1) {
        each?.(b);
        const ins = [0, 1, 2, 3].map((c) => new Float32Array(wasm.memory.buffer, wasm.fx_in(h, c), BLOCK));
        for (let k = 0; k < BLOCK; k += 1, i += 1) {
          const [l, r] = source ? source(i) : [0, 0];
          ins[0][k] = ins[2][k] = l;
          ins[1][k] = ins[3][k] = r;
        }
        const t0 = performance.now();
        wasm.fx_process(h, BLOCK);
        const took = performance.now() - t0;
        spent += took;
        if (b > blocks / 4) slowest = Math.max(slowest, took);
        for (const c of [0, 1]) out[c].set(new Float32Array(wasm.memory.buffer, wasm.fx_out(h, c), BLOCK), b * BLOCK);
      }
      const seconds = (blocks * BLOCK) / sampleRate;
      return { out, cpu: spent / 10 / seconds, slowest: slowest / 10 / (BLOCK / sampleRate) };
    },
  };
  wasm.fx_seed(h, seed);
  if (DEF.tempo) wasm.fx_tempo(h, 120);
  fx.set(fullValues(DEF, state.values));
  if (state.data && encodeData) fx.data(state.data);
  wasm.fx_reset(h);
  return fx;
}

/** Repeatable noise in bursts, a chord under it: something of everything. */
export function music(sampleRate) {
  let s = 12345;
  return (i) => {
    s = (Math.imul(s, 1103515245) + 12345) | 0;
    const t = i / sampleRate;
    const burst = Math.exp(-12 * (t % 0.5));
    const chord = Math.sin(2 * Math.PI * 110 * t) + Math.sin(2 * Math.PI * 164.8 * t) + Math.sin(2 * Math.PI * 277.2 * t);
    const n = s / 2 ** 31;
    return [0.12 * chord + 0.35 * burst * n, 0.12 * chord - 0.2 * burst * n];
  };
}

export function measure([l, r], from = 0) {
  let peak = 0, power = 0, bad = -1;
  for (let i = from; i < l.length; i += 1) {
    const a = Math.max(Math.abs(l[i]), Math.abs(r[i]));
    if (!Number.isFinite(l[i]) || !Number.isFinite(r[i])) { bad = i; break; }
    if (a > peak) peak = a;
    power += l[i] ** 2 + r[i] ** 2;
  }
  return { peak, rms: Math.sqrt(power / (2 * (l.length - from))), bad };
}

if (process.argv[1] !== fileURLToPath(import.meta.url)) { /* imported */ } else {
  const secs = (sr, s) => Math.ceil((s * sr) / BLOCK);
  const db = (x) => (x > 0 ? `${(20 * Math.log10(x)).toFixed(1)} dB` : "silent");

  for (const sr of [44100, 48000, 96000]) {
    const fx = await make(sr);
    const pages = fx.wasm.memory.buffer.byteLength;
    const run = fx.run(secs(sr, 3), music(sr));
    const m = measure(run.out);
    if (m.bad >= 0) problems.push(`${sr} Hz: not a number at sample ${m.bad}`);
    if (m.rms < 1e-5) problems.push(`${sr} Hz: silent`);
    if (m.peak > 8) problems.push(`${sr} Hz: peak ${m.peak.toFixed(1)}`);
    if (fx.wasm.memory.buffer.byteLength !== pages) notes.push(`${sr} Hz: memory grew while processing (an allocation in the audio thread)`);
    // Silence after sound: does it die, and does it get slow (denormals)?
    const tail = fx.run(secs(sr, 12), null);
    const end = measure(tail.out, tail.out[0].length - sr);
    const late = fx.run(secs(sr, 2), null);
    if (late.cpu > 1.5 * run.cpu + 0.5) problems.push(`${sr} Hz: silence costs more than sound (${late.cpu.toFixed(1)} % against ${run.cpu.toFixed(1)} %): denormals?`);
    console.log(`  ${sr} Hz: built in ${fx.took.toFixed(0)} ms, ${(fx.wasm.memory.buffer.byteLength / 2 ** 20).toFixed(1)} MB; peak ${m.peak.toFixed(2)}, ${db(m.rms)}; ${run.cpu.toFixed(1)} % of a core, slowest block ${run.slowest.toFixed(0)} %; 12 s after: ${db(end.rms)}, ${late.cpu.toFixed(1)} %; latency ${fx.wasm.fx_latency(fx.h)}`);
  }

  // Reset really clears, and the same input gives the same output.
  {
    const fx = await make(48000);
    const a = fx.run(100, music(48000)).out[0].slice();
    fx.run(50, music(48000));
    fx.wasm.fx_reset(fx.h);
    const quiet = measure(fx.run(4, null).out);
    if (quiet.peak > 1e-3) notes.push(`${db(quiet.peak)} left after reset`);
    const b = (await make(48000)).run(100, music(48000)).out[0];
    if (a.some((x, i) => x !== b[i])) notes.push("two fresh instances with one seed differ");
  }

  // Presets.
  const loud = [];
  for (const preset of PRESETS) {
    const fx = await make(48000, preset);
    const run = fx.run(secs(48000, 2), music(48000));
    const m = measure(run.out);
    loud.push(`${preset.name} ${db(m.rms)} ${run.cpu.toFixed(1)} %`);
    if (m.bad >= 0) problems.push(`preset "${preset.name}": not a number`);
    if (m.rms < 1e-5) problems.push(`preset "${preset.name}": silent`);
    if (m.peak > 8) problems.push(`preset "${preset.name}": peak ${m.peak.toFixed(1)}`);
  }
  if (loud.length) console.log(`  presets: ${loud.join("; ")}`);

  // Every parameter at both ends: alive, and does it do anything?
  const base = (await make(48000)).run(secs(48000, 1), music(48000)).out;
  const idle = [];
  for (const p of DEF.params) {
    let moved = false;
    for (const v of p.choices ? p.choices.map((_, i) => i) : [p.min, p.max]) {
      if (v === p.def) continue;
      const fx = await make(48000, { values: { [p.key]: v } });
      const run = fx.run(secs(48000, 1), music(48000));
      const m = measure(run.out);
      if (m.bad >= 0) problems.push(`${p.key} = ${v}: not a number`);
      if (m.peak > 20) problems.push(`${p.key} = ${v}: peak ${m.peak.toFixed(1)}`);
      moved ||= run.out.some((x, c) => x.some((s, i) => Math.abs(s - base[c][i]) > 1e-6));
      const text = textOf(p, v);
      const back = parseTyped(p, text);
      if (back === null || Math.abs(back - v) > 0.02 * Math.max(Math.abs(v), (p.max - p.min) / 10)) problems.push(`${p.key}: "${text}" reads back as ${back}, not ${v}`);
    }
    if (!moved) idle.push(p.key);
  }
  if (idle.length) notes.push(`no effect from the default patch (fine if another control enables them): ${idle.join(", ")}`);

  // Everything thrown about while it runs.
  {
    let s = 99;
    const random = () => ((s = (Math.imul(s, 1664525) + 1013904223) >>> 0) / 2 ** 32);
    const fx = await make(48000);
    const pages = fx.wasm.memory.buffer.byteLength;
    const run = fx.run(secs(48000, 20), music(48000), (b) => {
      if (b % 8) return;
      const p = DEF.params[Math.floor(random() * DEF.params.length)];
      if (p) fx.set({ [p.key]: held(p, fromUnit(p, random())) });
    });
    const m = measure(run.out);
    if (m.bad >= 0) problems.push(`random moves: not a number at ${(m.bad / 48000).toFixed(1)} s`);
    if (m.peak > 50) problems.push(`random moves: peak ${m.peak.toFixed(0)}`);
    if (fx.wasm.memory.buffer.byteLength !== pages) notes.push("memory grew during random moves (an allocation in the audio thread)");
    console.log(`  random moves for 20 s: peak ${m.peak.toFixed(2)}, ${run.cpu.toFixed(1)} % of a core, slowest block ${run.slowest.toFixed(0)} %`);
    if (run.slowest > 70) notes.push(`a block took ${run.slowest.toFixed(0)} % of its time while parameters moved`);
  }

  for (const n of notes) console.log(`  note: ${n}`);
  for (const p of problems) console.log(`  PROBLEM: ${p}`);
  console.log(problems.length ? `${name}: ${problems.length} problem(s)` : `${name}: ok`);
  process.exit(problems.length ? 1 : 0);
}
