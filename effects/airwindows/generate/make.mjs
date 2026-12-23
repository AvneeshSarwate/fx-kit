// Makes dsp/*.hpp, algorithms.hpp, algorithms.js and help.js from ../../upstream/airwin2rack/src/autogen_airwin
// and ../../upstream/airwin2rack/res/awpdoc, for the algorithms named in algorithms.mjs. Their output is
// committed: run this only after changing that list or updating the sources.
//
//   node generate/make.mjs            (needs a native clang++)
//   node generate/make.mjs --probe D  only builds the native reference program, in folder D (see test.mjs)
import { execFileSync } from "node:child_process";
import { mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { ALGORITHMS, CATEGORIES } from "./algorithms.mjs";

const here = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const upstream = resolve(here, "../../upstream/airwin2rack");
const source = (file) => readFileSync(`${upstream}/src/autogen_airwin/${file}`, "utf8").replaceAll("\r\n", "\n");
const fail = (text) => { throw new Error(text); };

/** What is between the brace at or after `from` and its partner. */
function braces(text, from) {
  const open = text.indexOf("{", from);
  let depth = 0;
  for (let i = open; i < text.length; i += 1) {
    if (text[i] === "{") depth += 1;
    else if (text[i] === "}" && --depth === 0) return text.slice(open + 1, i);
  }
  return fail("unbalanced braces");
}

/** The changes to the author's code, all of them here. */
function patch(text) {
  return text
    // long double is software arithmetic in Wasm.
    .replace(/\blong double\b/g, "double")
    .replace(/\b(\d+\.\d*(?:[eE][+-]?\d+)?|\d+[eE][+-]?\d+)[lL]\b/g, "$1")
    // Bits instead of library calls, for the same numbers.
    .replace(/\bfrexpf\(\(float\)(\w+), &expon\);/g, "expon = exponentOf((float)$1);")
    .replace(/\bpow\(2,expon\+62\)/g, "powerOfTwo(expon+62)")
    // Each instance has its own generator, which it can be told the seed of.
    .replace(/\brand\(\)/g, "random()");
}

function port(id) {
  const [header, cpp, proc] = [source(`${id}.h`), source(`${id}.cpp`), source(`${id}Proc.cpp`)];
  const names = braces(header, header.indexOf("enum {"));
  const classAt = header.search(new RegExp(`class ${id} :`));
  const constants = header.slice(header.indexOf("};", header.indexOf("enum {")) + 2, classAt)
    .split("\n").filter((line) => !/kNumPrograms|kNumInputs|kNumOutputs|kUniqueId/.test(line)).join("\n").replace(/^\s*\/\/\s*$/gm, "").trim();
  let members = braces(header, classAt);
  members = members.slice(members.indexOf("private:") + 8)
    .replace(/^.*_programName.*\n/m, "").replace(/^.*_canDo.*\n/m, "");
  const start = braces(cpp, cpp.indexOf(`${id}::${id}(`)).split("\n")
    .filter((line) => !/^\s*(_canDo|setNumInputs|setNumOutputs|setUniqueID|canProcessReplacing|canDoubleReplacing|programsAreChunks|vst_strncpy)\b/.test(line)).join("\n");
  const set = braces(cpp, cpp.indexOf(`${id}::setParameter(`));
  const at = proc.indexOf(`void ${id}::processReplacing(`);
  if (proc.slice(proc.indexOf("namespace "), at).split("\n").length > 3) fail(`${id}: helpers before processReplacing`);
  let process = braces(proc, at);
  // Shared by every instance in the original.
  const statics = [];
  process = process.replace(/^\s*static (\w+) (\w+) = ([^;]+);\n/gm, (_, type, name, value) => {
    statics.push(`\t${type} ${name} = ${value}; // was static in processReplacing\n`);
    return "";
  });
  const code = patch(`// ${id}, by Chris Johnson (Airwindows), MIT licence. Made by generate/make.mjs from
// src/autogen_airwin/${id}{.h,.cpp,Proc.cpp}; its changes are listed there.
#pragma once
#include "../algorithm.hpp"

namespace airwindows::${id} {
enum {${names}};${constants ? `\n${constants}` : ""}

struct ${id} final : Algorithm {
${id}(double rate, uint32_t seed) : Algorithm(rate, seed) {${start}}

void setParameter(VstInt32 index, float value) override {${set}}

void processReplacing(float **inputs, float **outputs, VstInt32 sampleFrames) override {${process}}

private:
${statics.join("")}${members.trimEnd().replace(/^\n+/, "")}
};
}  // namespace
`);
  if (/\bstatic\b|long double|\brand\(/.test(code.replace(/\/\/.*/g, ""))) fail(`${id}: something is left to patch`);
  return code.replace(/[ \t]+$/gm, "");
}

// ---- the originals, compiled for this machine, to ask them for their texts
const probe = process.argv.includes("--probe") ? resolve(process.argv.at(-1)) : mkdtempSync(`${tmpdir()}/airwindows-`);
const program = `${probe}/probe`;
writeFileSync(`${probe}/list.inc`, ALGORITHMS.map(({ id }) => `X(${id})`).join("\n"));
// (An #endif before the closing brace: the headers cannot be read twice.)
writeFileSync(`${probe}/sources.inc`, ALGORITHMS.map(({ id }) => `#include "${id}.cpp"\n#define __${id}_H\n#include "${id}Proc.cpp"`).join("\n"));
// Some installs of Apple's tools do not find the C++ library's headers by themselves.
const sdk = process.platform === "darwin" ? execFileSync("xcrun", ["--show-sdk-path"], { encoding: "utf8" }).trim() : "";
const library = sdk ? ["-isysroot", sdk, "-nostdinc++", "-isystem", `${sdk}/usr/include/c++/v1`] : [];
execFileSync("python3", [`${upstream}/../../tools/slot.py`, "compile", "4", "--", "clang++", "-O1", "-w", "-std=c++20", "-ffp-contract=off", ...library,
  `-I${probe}`, `-I${upstream}/src/autogen_airwin`, `-I${upstream}/src`, `${here}/generate/probe.cpp`, `${upstream}/src/airwin_consolidated_base.cpp`, "-o", program], { stdio: "inherit" });
if (process.argv.includes("--probe")) process.exit(0);
const asked = JSON.parse(execFileSync(program, ["texts"], { encoding: "utf8", maxBuffer: 2 ** 28 }));
rmSync(probe, { recursive: true });

/** The text of a parameter as steps, or as `a + b f(x)`, checked against every sample. */
function textOf(id, { label, texts }) {
  const n = texts.length - 1;
  const distinct = [...new Set(texts)];
  const numbers = texts.map((t) => (/^\s*-?\d+(\.\d+)?\s*$/.test(t) ? Number(t) : t === "-inf" ? -Infinity : NaN));
  const words = numbers.some(Number.isNaN);
  if (words || (distinct.length <= 24 && distinct.every((t) => /^\d+$/.test(t)))) {
    // Even spacing from 0 to 1 must land in every step.
    const steps = distinct.map((_, i) => texts[Math.round((i / (distinct.length - 1)) * n)]);
    if (steps.some((t, i) => t !== distinct[i])) fail(`${id}: steps are not even: ${distinct}`);
    return { choices: distinct };
  }
  const unit = { hz: "Hz" }[label.trim()] ?? label.trim();
  const shapes = { x: (x) => x, x2: (x) => x * x, x4: (x) => x ** 4, dB: (x) => 20 * Math.log10(x) };
  for (const [shape, f] of Object.entries(shapes)) {
    const [a, b] = shape === "dB" ? [0, 1] : [numbers[0], numbers[n] - numbers[0]];
    // int2string cuts the decimals off, float2string keeps four.
    const room = distinct.every((t) => !t.includes(".")) ? 1.001 : 0.002;
    if (numbers.every((v, i) => v === -Infinity || Math.abs(a + b * f(i / n) - v) < room)) {
      const round = (v) => Number(v.toPrecision(6));
      return { shape, a: round(a), b: round(b), ...(unit ? { unit } : {}) };
    }
  }
  return fail(`${id}: no formula for ${texts[0]} ... ${texts[n]}`);
}

mkdirSync(`${here}/dsp`, { recursive: true });
for (const file of readdirSync(`${here}/dsp`)) rmSync(`${here}/dsp/${file}`);
const table = [];
const help = {};
for (const algorithm of ALGORITHMS) {
  const { id, category, line, params } = algorithm;
  if (!CATEGORIES.includes(category)) fail(`${id}: no category ${category}`);
  writeFileSync(`${here}/dsp/${id}.hpp`, port(id));
  const own = asked[id];
  if (own.length !== params.length) fail(`${id} has ${own.length} parameters: ${own.map((p) => p.name)}`);
  table.push({ id, category, line, params: own.map((p, i) => {
    const [name, about, { unit, def, names, mid } = {}] = params[i];
    const text = textOf(`${id} ${p.name}`, p);
    // `names` for steps that the plugin does not name itself, or names after hardware.
    if (names && text.choices && names.length !== text.choices.length) fail(`${id} ${name}: ${text.choices}`);
    return { name, def: def ?? Number(p.def.toPrecision(6)), ...(names ? { choices: names } : text), ...(unit ? { unit } : {}), ...(mid ? { mid } : {}), ...(about ? { help: about } : {}) };
  }) });
  help[id] = readFileSync(`${upstream}/res/awpdoc/${id}.txt`, "utf8").replace(/^#\s*/, "").trim();
}
const list = (items) => items.map((x) => `  ${JSON.stringify(x)},\n`).join("");
writeFileSync(`${here}/algorithms.js`, `// Made by generate/make.mjs from the plugins themselves and generate/algorithms.mjs.
// A parameter is 0 to 1; its text is one of \`choices\`, evenly spaced, or a + b x, x², x⁴ or dB. With \`mid\`, 0.5 does nothing.
export const CATEGORIES = ${JSON.stringify(CATEGORIES)};
export const ALGORITHMS = [
${list(table)}];
`);
writeFileSync(`${here}/help.js`, `// The author's own notes (res/awpdoc), unchanged. Made by generate/make.mjs.
export const HELP = {
${Object.entries(help).map(([id, text]) => `  ${id}: ${JSON.stringify(text)},\n`).join("")}};
`);
const bits = (test) => table.map(({ params }) => params.reduce((sum, p, i) => sum | (test(p) ? 1 << i : 0), 0));
writeFileSync(`${here}/algorithms.hpp`, `// Made by generate/make.mjs.
#pragma once
${table.map(({ id }) => `#include "dsp/${id}.hpp"\n`).join("")}
#define AIRWINDOWS_ALL(X) \\
${table.map(({ id }) => `  X(${id})`).join(" \\\n")}

namespace airwindows {
constexpr int kAlgorithms = ${table.length};
constexpr int kParameters[kAlgorithms] = {${table.map(({ params }) => params.length).join(", ")}};
/// A bit for each parameter that moves in steps, and so is not smoothed.
constexpr int kStepped[kAlgorithms] = {${bits((p) => p.choices).join(", ")}};
}
`);
console.log(`${table.length} algorithms`);
