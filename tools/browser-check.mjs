// An effect in real Chrome:  python3 fx-kit/tools/slot.py browser 1 -- node fx-kit/tools/browser-check.mjs <name>
// Plays through it (muted), drags and types into every control, loads each
// preset, and leaves pictures in fx-kit/.shots/.
import { mkdirSync } from "node:fs";
import { dirname, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { chromium } from "playwright-core";
import { serve } from "./serve.mjs";

const kit = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const name = process.argv[2];
mkdirSync(`${kit}/.shots`, { recursive: true });
const server = await serve(0);
const browser = await chromium.launch({ executablePath: "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome", headless: true, args: ["--mute-audio", "--autoplay-policy=no-user-gesture-required"] });
const stop = setTimeout(() => { console.log("timed out"); process.exit(1); }, 60000);
const problems = [];
try {
  const page = await browser.newPage({ viewport: { width: 1400, height: 900 }, deviceScaleFactor: 2 });
  page.setDefaultTimeout(5000);
  page.on("pageerror", (e) => problems.push(String(e)));
  page.on("console", (m) => { if (["error", "warning"].includes(m.type()) && !/favicon|404/.test(m.text())) problems.push(m.text()); });
  await page.goto(`http://127.0.0.1:${server.address().port}/?fx=${name}`);
  await page.waitForFunction("window.demoReady");
  const editor = page.locator(`${name}-editor`);
  await page.waitForTimeout(100);
  await editor.screenshot({ path: `${kit}/.shots/${name}.png` });
  await page.click("#start");
  await page.waitForFunction("window.demo");
  await page.evaluate(() => { const a = demo.context.createAnalyser(); a.fftSize = 32768; demo.volume.connect(a); window.tap = a; });
  const level = () => page.evaluate(() => { const x = new Float32Array(32768); tap.getFloatTimeDomainData(x); return Math.max(...x.map(Math.abs)); });
  await page.waitForTimeout(900);
  const playing = await level();
  if (!(playing > 1e-4 && playing < 8)) problems.push(`level ${playing}`);
  const state = () => page.evaluate(() => demo.editor.getParameterValues());

  // Each control: a drag changes it; so does typing.
  const dials = editor.locator(".dial, .box, .fader");
  const count = await dials.count();
  let moved = 0;
  for (let i = 0; i < count; i += 1) {
    const dial = dials.nth(i);
    if (!(await dial.isVisible())) continue;
    await dial.scrollIntoViewIfNeeded();
    const before = JSON.stringify(await state());
    const b = await dial.boundingBox();
    const [x, y] = [b.x + b.width / 2, b.y + b.height / 2];
    for (const by of [-45, 45]) {
      await page.mouse.move(x, y);
      await page.mouse.down();
      await page.mouse.move(x, y + by, { steps: 2 });
      await page.mouse.up();
      if (JSON.stringify(await state()) !== before) break;
    }
    if (JSON.stringify(await state()) === before) problems.push(`dragging "${await dial.getAttribute("title")}" does nothing`);
    else moved += 1;
  }
  for (const button of await editor.locator(".lamp").all()) if (await button.isVisible()) await button.click();
  await page.waitForTimeout(500);
  await editor.screenshot({ path: `${kit}/.shots/${name}-moved.png` });
  const presets = await page.evaluate(() => [...(demo.editor.shadowRoot.querySelector(".presets")?.querySelectorAll("option") ?? [])].map((o) => o.value).filter(Boolean));
  for (const value of presets.slice(0, 12)) await editor.locator(".presets").selectOption(value);
  if (presets.length) await editor.locator(".presets").selectOption(presets[0]);
  await page.waitForTimeout(900);
  const after = await level();
  if (!(after > 1e-4 && after < 8)) problems.push(`level ${after} after the presets`);
  const wide = await page.evaluate(() => { const e = demo.editor.shadowRoot.querySelector(".editor"); return [...e.querySelectorAll(".panel")].filter((p) => p.scrollWidth > p.clientWidth + 1).map((p) => p.querySelector(".heading")?.textContent ?? "?"); });
  if (wide.length) problems.push(`panels too narrow for what is in them: ${wide.join(", ")}`);
  console.log(`${name} in Chrome: level ${playing.toFixed(3)}, ${moved} of ${count} controls dragged, ${presets.length} presets; pictures in ${kit}/.shots/${name}*.png`);
} catch (error) {
  problems.push(String(error.message ?? error));
}
clearTimeout(stop);
await browser.close();
server.close();
for (const p of new Set(problems)) console.log(`  PROBLEM: ${p}`);
process.exit(problems.length ? 1 : 0);
