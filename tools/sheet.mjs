// The editors of some built effects on one page, as fx-kit/.shots/sheet.png:
//   python3 fx-kit/tools/slot.py browser 1 -- node fx-kit/tools/sheet.mjs <name...>
import { dirname, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { chromium } from "playwright-core";
import { serve } from "./serve.mjs";
const kit = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const server = await serve(0);
const browser = await chromium.launch({ executablePath: "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome", headless: true });
const page = await browser.newPage({ viewport: { width: 1300, height: 800 } });
page.on("pageerror", (e) => console.log(String(e)));
await page.goto(`http://127.0.0.1:${server.address().port}/?fx=${process.argv[2]}`);
await page.waitForFunction("window.demoReady");
await page.evaluate(async (names) => {
  document.body.replaceChildren();
  for (const name of names) {
    const effect = await import(`/${name}/index.js`);
    const Editor = Object.entries(effect).find(([k]) => /^register.*Editor$/.test(k))[1]();
    const editor = new Editor();
    editor.style.marginBottom = "14px";
    document.body.append(editor);
  }
}, process.argv.slice(2));
await page.waitForTimeout(600);
await page.screenshot({ path: `${kit}/.shots/sheet.png`, fullPage: true });
await browser.close();
server.close();
