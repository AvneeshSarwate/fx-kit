// Rewrites the table of originals in README.md from the submodules' pins:
//   node tools/sources.mjs      (run it after moving one)
import { execFileSync } from "node:child_process";
import { existsSync, readdirSync, readFileSync, writeFileSync } from "node:fs";
import { dirname, resolve } from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";

const kit = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const git = (...args) => execFileSync("git", ["-C", kit, ...args], { encoding: "utf8" }).trim();
const effects = [];
for (const name of readdirSync(`${kit}/effects`)) {
  if (!existsSync(`${kit}/effects/${name}/fx.config.mjs`)) continue;
  const { DEF } = await import(pathToFileURL(`${kit}/effects/${name}/def.js`));
  const config = readFileSync(`${kit}/effects/${name}/fx.config.mjs`, "utf8");
  const libs = JSON.parse(/libs: (\[.*?\])/.exec(config)?.[1] ?? "[]").map((lib) => `lib/${lib}`);
  effects.push({ name, title: DEF.title, license: DEF.license, from: [/upstream: "([^"]+)"/.exec(config)[1], ...libs] });
}
const rows = git("ls-files", "-s", "upstream").split("\n").map((line) => {
  const [, commit, , path] = line.split(/\s+/);
  const url = git("config", "-f", ".gitmodules", `submodule.${path}.url`).replace(/\.git$/, "");
  const used = effects.filter(({ from }) => from.includes(path.replace("upstream/", "")));
  const licenses = path.includes("/lib/") ? "" : [...new Set(used.map((e) => e.license))].join(", ");
  return { lib: path.includes("/lib/"), text: `| ${used.map((e) => `[${e.title}](effects/${e.name})`).join(", ")} | [${url.replace("https://github.com/", "")}](${url}) | [\`${commit.slice(0, 7)}\`](${url}/tree/${commit}) | ${licenses} |` };
});
rows.sort((a, b) => a.lib - b.lib);
const table = `<!-- sources: made by tools/sources.mjs -->\n| Effect | Original | Built from | Licence |\n|---|---|---|---|\n${rows.map((r) => r.text).join("\n")}\n<!-- /sources -->`;
const readme = readFileSync(`${kit}/README.md`, "utf8");
writeFileSync(`${kit}/README.md`, readme.replace(/<!-- sources[^]*<!-- \/sources -->/, () => table));
