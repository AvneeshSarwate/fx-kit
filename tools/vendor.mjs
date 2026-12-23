// Copies built effects into an app's repo:  node fx-kit/tools/vendor.mjs <packages/fx> [name...]
// With no names, only the kit. The catalogue lists every effect found there.
import { cpSync, existsSync, mkdirSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { dirname, resolve } from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";

const kit = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const [to, ...names] = process.argv.slice(2);
const dir = resolve(to);
/** The catalogue's order; an effect must be here to be offered. */
const GROUPS = {
  Drive: ["tube-amp", "tape", "airwindows"],
  Dynamics: ["bus-compressor", "character-compressor", "multiband-compressor"],
  EQ: ["passive-eq"],
  Modulation: ["juno-chorus", "ensemble", "phaser", "surge-phaser", "surge-flanger", "vibe", "tremolo", "rotary"],
  Delay: ["dub-delay", "bbd-delay", "delay-matrix"],
  Reverb: ["plate", "cloud-reverb", "hall", "room", "spring"],
};
mkdirSync(dir, { recursive: true });
for (const [source, name] of [[`${kit}/kit`, "kit"], ...names.map((n) => [`${kit}/out/${n}`, n])]) {
  if (!existsSync(source)) throw new Error(`${source} is not built`);
  rmSync(`${dir}/${name}`, { recursive: true, force: true });
  cpSync(source, `${dir}/${name}`, { recursive: true });
}
const listed = new Set(Object.values(GROUPS).flat());
const there = readdirSync(dir).filter((n) => existsSync(`${dir}/${n}/index.js`));
for (const n of there) if (!listed.has(n)) throw new Error(`${n} is not in vendor.mjs's GROUPS`);
const entries = [];
for (const [group, members] of Object.entries(GROUPS)) {
  for (const kind of members.filter((n) => there.includes(n))) {
    const { DEF } = await import(pathToFileURL(`${dir}/${kind}/def.js`));
    entries.push(`  { kind: "${kind}", group: "${group}", title: ${JSON.stringify(DEF.title)}, sidechain: ${Boolean(DEF.sidechain)}, load: () => import("./${kind}/index.js") },`);
  }
}
writeFileSync(`${dir}/catalog.js`, `// @ts-self-types="./catalog.d.ts"\n// Made by fx-kit/tools/vendor.mjs.\nexport const EFFECTS = [\n${entries.join("\n")}\n];\n`);
writeFileSync(`${dir}/catalog.d.ts`, `import type { FxEffect } from "./kit/fx-values.js";
export interface FxListing {
  kind: string;
  group: string;
  title: string;
  /** Takes a second input that drives it. */
  sidechain: boolean;
  /** The effect: def, presets, Wasm URL and its register...Editor function. */
  load(): Promise<FxEffect & Record<string, unknown>>;
}
export const EFFECTS: FxListing[];
`);
console.log(`${dir}: ${there.join(", ")}`);
