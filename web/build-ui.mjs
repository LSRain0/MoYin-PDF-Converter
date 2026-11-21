// Concatenate web/styles and web/js into one HTML page for IDR_WEB_UI.
// build-ui.ps1 shells out to this file when Node is available; keep the two in sync.

import { mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";

const webDirectory = dirname(fileURLToPath(import.meta.url));
const projectRoot = dirname(webDirectory);
const outputPath = join(projectRoot, "native", "generated", "web-ui.html");

const jsFiles = [
  "math-extensions.js",
  "host-protocol.js",
  "sanitize.js",
  "host.js",
  "render.js",
  "app.js"
];

function read(relativePath) {
  return readFileSync(join(webDirectory, relativePath), "utf8");
}

const shell = read("index.html");
const cssMarker = "/*__INKSTONE_APP_CSS__*/";
const jsMarker = "/*__INKSTONE_APP_JS__*/";
if (!shell.includes(cssMarker) || !shell.includes(jsMarker)) {
  throw new Error("web/index.html 缺少界面拼接标记");
}

const css = read(join("styles", "app.css"));
let js = "";
for (const fileName of jsFiles) {
  let source = read(join("js", fileName));
  source = source.replace(/^export\s+/gm, "");
  js += `\n${source.replace(/^\uFEFF/, "")}\n`;
}

let page = shell.replace(cssMarker, () => css).replace(jsMarker, () => js);
if (/^export\s+/m.test(page) || page.includes(cssMarker) || page.includes(jsMarker)) {
  throw new Error("界面拼接后仍含 export 或拼接标记");
}

const doctypeAt = page.toLowerCase().indexOf("<!doctype html>");
const katexCssAt = page.indexOf("__INKSTONE_KATEX_CSS__");
const katexJsAt = page.indexOf("__INKSTONE_KATEX_JS__");
if (doctypeAt !== 0 || katexCssAt < 0 || katexJsAt < doctypeAt) {
  throw new Error("KaTeX 占位符必须留在 DOCTYPE 之后，供 NavigateToString 替换");
}
if (!page.includes("function buildMathExtensions")) {
  throw new Error("拼接页面缺少 buildMathExtensions");
}

mkdirSync(dirname(outputPath), { recursive: true });
writeFileSync(outputPath, page, "utf8");
console.log(`界面已拼接：${outputPath}`);
