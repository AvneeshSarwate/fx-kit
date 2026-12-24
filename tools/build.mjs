// Builds and checks effects:  node tools/build.mjs <name...|all> [--clean] [--no-check]
//
// effects/<name>/ holds fx.config.mjs, def.js, editor.js, README.md and the C++.
// Objects go to .build/<name>/, the finished package to out/<name>/.
import { execFileSync, spawn } from "node:child_process";
import { cpSync, existsSync, mkdirSync, readdirSync, readFileSync, rmSync, statSync, writeFileSync } from "node:fs";
import { basename, dirname, isAbsolute, resolve } from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";
import { createHash } from "node:crypto";

const kit = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const flag = (name) => process.argv.includes(name);
const args = process.argv.slice(2).filter((arg) => !arg.startsWith("--"));
const names = args[0] === "all" ? readdirSync(`${kit}/effects`).filter((n) => existsSync(`${kit}/effects/${n}/fx.config.mjs`)) : args.map((arg) => basename(resolve(arg)));
if (names.length !== 1) {
  // Three at a time, each its own process; the compilers share four slots.
  const failed = [];
  const queue = [...names];
  await Promise.all([1, 2, 3].map(async () => {
    for (let next = queue.shift(); next; next = queue.shift()) {
      const code = await new Promise((done) => {
        let said = "";
        const child = spawn("node", [fileURLToPath(import.meta.url), next, ...process.argv.slice(2).filter((arg) => arg.startsWith("--"))]);
        for (const stream of [child.stdout, child.stderr]) stream.on("data", (text) => (said += text));
        child.on("exit", (result) => { process.stdout.write(said); done(result); });
      });
      if (code !== 0) failed.push(next);
    }
  }));
  console.log(failed.length ? `FAILED: ${failed.join(", ")}` : `all ${names.length} built`);
  process.exit(failed.length || !names.length ? 1 : 0);
}
const dir = `${kit}/effects/${names[0]}`;
const config = (await import(pathToFileURL(`${dir}/fx.config.mjs`))).default;
const { DEF, PRESETS, METERS = [] } = await import(pathToFileURL(`${dir}/def.js`));
const { name } = DEF;
const work = `${kit}/.build/${name}`;
const out = `${kit}/out/${name}`;
const from = (path) => (isAbsolute(path) ? path : resolve(dir, path));
const upstream = `${kit}/upstream/${config.upstream}`;
for (const path of [`upstream/${config.upstream}`, ...(config.libs ?? []).map((lib) => `upstream/lib/${lib}`)]) {
  if (existsSync(`${kit}/${path}/.git`)) continue;
  console.error(`${path} is not here:  git submodule update --init ${path}`);
  process.exit(1);
}
if (flag("--clean")) rmSync(work, { recursive: true, force: true });
mkdirSync(work, { recursive: true });

// ---- def.js, checked, and as C++
const problems = [];
const keys = new Set();
for (const p of DEF.params) {
  if (!/^[a-zA-Z]\w*$/.test(p.key)) problems.push(`"${p.key}" is not an identifier`);
  if (keys.has(p.key)) problems.push(`"${p.key}" twice`);
  keys.add(p.key);
  if (!p.name) problems.push(`${p.key} has no name`);
  if (![p.min, p.max, p.def].every(Number.isFinite) || p.def < p.min || p.def > p.max) problems.push(`${p.key}: bad range or default`);
  if (p.curve === "log" && !(p.min > 0)) problems.push(`${p.key}: a log curve needs min above 0`);
  if (p.choices && (p.min !== 0 || p.max !== p.choices.length - 1)) problems.push(`${p.key}: ${p.choices.length} choices need the range 0 to ${p.choices.length - 1}`);
}
for (const preset of PRESETS) {
  for (const [key, v] of Object.entries(preset.values ?? {})) {
    const p = DEF.params.find((x) => x.key === key);
    if (!p) problems.push(`preset "${preset.name}": no parameter "${key}"`);
    else if (!(v >= p.min && v <= p.max)) problems.push(`preset "${preset.name}": ${key} = ${v} is out of range`);
  }
}
if (problems.length) {
  console.error(`def.js:\n  ${problems.join("\n  ")}`);
  process.exit(1);
}
const header = `// Made from def.js.
#pragma once
namespace fx::P {
enum : int { ${DEF.params.map((p) => `${p.key}_`.replace(/_$/, "")).join(", ")}${DEF.params.length ? ", " : ""}count };
inline constexpr double defaults[count + 1] = { ${[...DEF.params.map((p) => p.def), 0].join(", ")} };
enum : int { ${METERS.map((m) => `meter_${m}`).join(", ")}${METERS.length ? ", " : ""}meterCount };
}
`;
if (!existsSync(`${work}/fx_params.hpp`) || readFileSync(`${work}/fx_params.hpp`, "utf8") !== header) writeFileSync(`${work}/fx_params.hpp`, header);

// ---- objects
const slot = (pool, count, command) => new Promise((done, fail) => {
  const child = spawn("python3", [`${kit}/tools/slot.py`, pool, String(count), "--", ...command], { stdio: "inherit" });
  child.on("exit", (code) => (code === 0 ? done() : fail(new Error(`${basename(command[0])} failed`))));
});
const shared = ["-O3", "-msimd128", "-DNDEBUG", "-fno-math-errno", "-fvisibility=hidden", `-I${work}`, `-I${kit}/include`,
  ...(config.include ?? []).map((i) => `-I${from(i)}`), ...(config.define ?? []).map((d) => `-D${d}`), ...(config.flags ?? [])];
const command = (source) => {
  const c = source.endsWith(".c");
  return [c ? "emcc" : "em++", ...shared, c ? `-std=${config.cStd ?? "gnu11"}` : `-std=${config.std ?? "gnu++20"}`,
    ...(c ? [] : ["-fno-exceptions", "-fno-rtti", ...(config.cxxflags ?? [])])];
};
/** Up to date if the command and every file it read are unchanged. */
const fresh = (object, stamp) => {
  if (!existsSync(object) || !existsSync(`${object}.cmd`) || readFileSync(`${object}.cmd`, "utf8") !== stamp) return false;
  const built = statSync(object).mtimeMs;
  const inputs = readFileSync(`${object}.d`, "utf8").replace(/\\\n/g, " ").replace(/^[^:]*:/, "").trim().split(/(?<!\\)\s+/);
  return inputs.every((path) => existsSync(path.replaceAll("\\ ", " ")) && statSync(path.replaceAll("\\ ", " ")).mtimeMs <= built);
};
const began = Date.now();
let compiled = 0;
const objects = await Promise.all(config.sources.map(async (path) => {
  const source = from(path);
  const object = `${work}/${basename(source)}.${createHash("md5").update(source).digest("hex").slice(0, 6)}.o`;
  const line = [...command(source), "-MMD", "-MF", `${object}.d`, "-c", source, "-o", object];
  if (fresh(object, line.join(" "))) return object;
  compiled += 1;
  // Four compilers at once, over every build on the machine.
  await slot("compile", 4, line);
  writeFileSync(`${object}.cmd`, line.join(" "));
  return object;
})).catch((error) => {
  console.error(error.message);
  process.exit(1);
});

// ---- the module
rmSync(out, { recursive: true, force: true });
mkdirSync(out, { recursive: true });
await slot("compile", 4, ["em++", "-O3", "-msimd128", "--no-entry", ...objects, "-o", `${out}/${name}.wasm`,
  "-sSTANDALONE_WASM=1", "-sALLOW_MEMORY_GROWTH=1", `-sINITIAL_MEMORY=${config.initialMemory ?? 4 * 2 ** 20}`, "-sSTACK_SIZE=262144", "-sFILESYSTEM=0",
  "-sERROR_ON_UNDEFINED_SYMBOLS=1", ...(config.ldflags ?? [])]);

// ---- the package
for (const file of ["def.js", "editor.js", "README.md", ...(config.files ?? [])]) if (existsSync(`${dir}/${file}`)) cpSync(`${dir}/${file}`, `${out}/${file}`, { recursive: true });
cpSync(from(config.license), `${out}/LICENSE`);
writeFileSync(`${out}/index.js`, `// @ts-self-types="./index.d.ts"\nexport * from "./def.js";\nexport * from "./editor.js";\nexport const wasmUrl = new URL("./${name}.wasm", import.meta.url).href;\n`);
const register = `register${name.split("-").map((w) => w[0].toUpperCase() + w.slice(1)).join("")}Editor`;
if (!readFileSync(`${dir}/editor.js`, "utf8").includes(`export const ${register} `)) {
  console.error(`editor.js should export const ${register}`);
  process.exit(1);
}
writeFileSync(`${out}/index.d.ts`, `import type { FxDef, FxPreset } from "../kit/fx-values.js";
import type { FxEditorElement } from "../kit/fx-editor.js";
export declare const DEF: FxDef;
export declare const PRESETS: FxPreset[];
export declare const METERS: string[];
export declare const wasmUrl: string;
export declare const encodeData: ((data: any) => Uint8Array) | undefined;
/** Defines <${name}-editor>. */
export declare const ${register}: () => { new (): FxEditorElement };
`);
if (!/export (const|\{[^}]*)\s*METERS/.test(readFileSync(`${dir}/def.js`, "utf8"))) writeFileSync(`${out}/index.js`, `${readFileSync(`${out}/index.js`, "utf8")}export const METERS = [];\n`);
const git = (at, ...args) => execFileSync("git", ["-C", at, ...args], { encoding: "utf8" }).trim();
const origin = (at) => ({ upstream: git(at, "remote", "get-url", "origin").replace(/\.git$/, ""), upstreamCommit: git(at, "rev-parse", "HEAD") });
const libs = (config.libs ?? []).map((lib) => origin(`${kit}/upstream/lib/${lib}`));
writeFileSync(`${out}/build.json`, `${JSON.stringify({ name, ...origin(upstream), basedOn: config.basedOn, libs, license: DEF.license }, null, 2)}\n`);

const used = Number(execFileSync("du", ["-sk", work], { encoding: "utf8" }).split("\t")[0]) / 1024;
console.log(`${name}: ${compiled} of ${objects.length} compiled in ${((Date.now() - began) / 1000).toFixed(1)} s; ${(statSync(`${out}/${name}.wasm`).size / 1024).toFixed(0)} KB of Wasm; ${used.toFixed(0)} MB of objects`);
if (used > 300) console.error(`${name}: more than 300 MB of build files; trim the sources`);
if (!flag("--no-check")) execFileSync("node", [`${kit}/tools/check.mjs`, name], { stdio: "inherit" });
