// The built effects to try by ear:  node fx-kit/tools/serve.mjs [port]
import { createServer } from "node:http";
import { existsSync, readdirSync, readFileSync, statSync } from "node:fs";
import { dirname, extname, resolve } from "node:path";
import { fileURLToPath } from "node:url";
const kit = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const TYPES = { ".js": "text/javascript", ".html": "text/html", ".wasm": "application/wasm", ".json": "application/json", ".svg": "image/svg+xml", ".png": "image/png" };
export function serve(port) {
  const server = createServer((request, response) => {
    const path = decodeURIComponent(new URL(request.url, "http://x").pathname);
    if (path === "/list") {
      response.setHeader("content-type", "application/json");
      return response.end(JSON.stringify(readdirSync(`${kit}/out`).filter((n) => existsSync(`${kit}/out/${n}/index.js`)).sort()));
    }
    const file = path.startsWith("/kit/") ? resolve(kit, `.${path}`) : path === "/" ? `${kit}/demo/index.html` : resolve(`${kit}/out`, `.${path}`);
    if (!file.startsWith(kit) || !existsSync(file) || !statSync(file).isFile()) return response.writeHead(404).end();
    response.setHeader("content-type", TYPES[extname(file)] ?? "application/octet-stream");
    response.setHeader("cache-control", "no-store");
    response.end(readFileSync(file));
  });
  return new Promise((done) => server.listen(port, "127.0.0.1", () => done(server)));
}
if (process.argv[1] === fileURLToPath(import.meta.url)) {
  const port = Number(process.argv[2] ?? 5310);
  await serve(port);
  console.log(`http://127.0.0.1:${port}/`);
}
