// Writes stacks.hpp and curves.js from Guitarix's sources:  node make-data.mjs
// - the parts of the tone stacks, from trunk/src/faust/tonestack.dsp
// - the frequency responses of the cabinets, for the editor, from
//   trunk/src/LV2/DSP/cab_data.cc (which C++ includes as it is)
import { readFileSync, writeFileSync } from "node:fs";
import { CABINETS, STACKS } from "./models.js";

const upstream = (path) => readFileSync(new URL(`../../upstream/guitarix/trunk/src/${path}`, import.meta.url), "utf8");

// ---- tone stacks
const source = upstream("faust/tonestack.dsp");
const unit = { k: 1e3, M: 1e6, nF: 1e-9, pF: 1e-12 };
const parts = STACKS.filter((s) => s.from && s.from !== "tone").map(({ from }) => {
  const block = new RegExp(`\\b${from} = environment \\{([\\s\\S]*?)\\n\\s*\\};`).exec(source)[1];
  return ["R1", "R2", "R3", "R4", "C1", "C2", "C3"].map((name) => {
    const [, value, u] = new RegExp(`${name} = ([\\d.]+):(\\w+);`).exec(block);
    return Number((Number(value) * unit[u]).toPrecision(6));
  });
});
writeFileSync(new URL("stacks.hpp", import.meta.url), `// Made by make-data.mjs from ../../upstream/guitarix/trunk/src/faust/tonestack.dsp (values from
// the CAPS plugins, based on work of D. T. Yeh). R1 to R4, C1 to C3.
#pragma once
constexpr double kStacks[][7] = {
${parts.map((p) => `    {${p.join(", ")}},`).join("\n")}
};
`);

// ---- cabinets
const data = upstream("LV2/DSP/cab_data.cc");
const impulse = (name) => {
  const m = new RegExp(`${name} __rt_data = \\{\\s*(\\d+),\\s*(\\d+),\\s*\\{([^}]*)\\}`).exec(data);
  return { rate: Number(m[2]), taps: m[3].split(",").map((x) => x.trim()).filter(Boolean).map(Number) };
};
const response = ({ rate, taps }, hz) => {
  let [re, im] = [0, 0];
  taps.forEach((x, i) => {
    re += x * Math.cos((2 * Math.PI * hz * i) / rate);
    im -= x * Math.sin((2 * Math.PI * hz * i) / rate);
  });
  return [re, im];
};
const POINTS = 97;
const grid = Array.from({ length: POINTS }, (_, i) => 20 * 1000 ** (i / (POINTS - 1)));
/** Mean power from 100 Hz to 5 kHz, each octave alike, as in tube_amp.cpp. */
const level = (ir) => {
  let power = 0;
  for (let i = 0; i < 48; i += 1) power += Math.hypot(...response(ir, 100 * 50 ** ((i + 0.5) / 48))) ** 2;
  return Math.sqrt(power / 48);
};
const curves = CABINETS.filter((c) => c.from).map(({ from }) => {
  const ir = impulse(from);
  const l = level(ir);
  return grid.map((hz) => Math.round(200 * Math.log10(Math.hypot(...response(ir, hz)) / l + 1e-4)) / 10);
});
const presence = grid.map((hz) => response(impulse("contrast_ir_desc"), hz).map((x) => Number(x.toFixed(4))));
writeFileSync(new URL("curves.js", import.meta.url), `// Made by make-data.mjs. At ${POINTS} frequencies from 20 Hz to 20 kHz.
/** Cabinets, dB. */
export const CABINET_CURVES = [
${curves.map((c) => `  ${JSON.stringify(c)},`).join("\n")}
];
/** The presence filter, [real, imaginary]. */
export const PRESENCE = ${JSON.stringify(presence)};
/** R1 to R4, C1 to C3 of the tone stacks. */
export const STACK_PARTS = [
${parts.map((p) => `  ${JSON.stringify(p)},`).join("\n")}
];
`);
