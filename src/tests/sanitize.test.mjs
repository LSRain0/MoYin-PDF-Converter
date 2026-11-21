// 预览净化：显式 DOMPurify 配置，以及不依赖 DOM 的二次剥离。
// DOMPurify 在无 document 的 Node 里不会真正净化，因此可执行片段交给 harden*。
//   node --test tests/sanitize.test.mjs

import test from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { createRequire } from "node:module";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { buildMathExtensions } from "../web/js/math-extensions.js";
import {
  MARKDOWN_URI_REGEXP,
  hardenPreviewHtml,
  hardenSvgMarkup,
  isAllowedMarkdownUri,
  markdownSanitizeConfig,
  mermaidSanitizeConfig
} from "../web/js/sanitize.js";

const require = createRequire(import.meta.url);
const testsDirectory = dirname(fileURLToPath(import.meta.url));
const projectRoot = join(testsDirectory, "..");
const { marked } = require(join(projectRoot, "native", "vendor", "marked.umd.js"));

const encodeBase64 = value => Buffer.from(String(value ?? ""), "utf8").toString("base64");
marked.use({ extensions: buildMathExtensions(encodeBase64) });

test("Markdown 净化配置禁止脚本容器并保留公式属性", () => {
  const config = markdownSanitizeConfig();
  assert.deepEqual(config.FORBID_TAGS, ["script", "iframe", "object", "form", "base"]);
  assert.deepEqual(config.ADD_ATTR, ["data-math", "data-display"]);
  assert.equal(config.USE_PROFILES.html, true);
  assert.equal(config.ALLOW_UNKNOWN_PROTOCOLS, false);
  assert.equal(config.ADD_TAGS, undefined);
  assert.equal(config.ALLOWED_URI_REGEXP, MARKDOWN_URI_REGEXP);

  const mermaid = mermaidSanitizeConfig();
  assert.deepEqual(mermaid.ADD_TAGS, ["style"]);
  assert.ok(mermaid.FORBID_TAGS.includes("script"));
  assert.ok(mermaid.FORBID_TAGS.includes("foreignObject"));
  assert.equal(mermaid.USE_PROFILES.svg, true);
  assert.equal(mermaid.ALLOW_UNKNOWN_PROTOCOLS, false);
});

test("链接只允许 http(s)、mailto、md-assets、file 与相对路径", () => {
  const allowed = [
    "https://example.com/doc",
    "http://example.com/a.png",
    "mailto:editor@example.com",
    "https://md-assets.local/image?path=cover.png",
    "file:///D:/Pictures/photo.jpg",
    "cover.png",
    "images/chart.png",
    "../assets/logo.png",
    "D:\\Pictures\\photo.jpg",
    "\\\\server\\share\\a.png"
  ];
  const blocked = [
    "javascript:alert(1)",
    "JavaScript:alert(1)",
    "data:text/html,hi",
    "data:image/svg+xml;base64,PHN2Zz4=",
    "vbscript:msgbox(1)",
    "blob:https://example.com/uuid",
    "//evil.example/a.png",
    "&#106;avascript:alert(1)",
    "java&#9;script:alert(1)"
  ];
  for (const value of allowed) {
    assert.equal(isAllowedMarkdownUri(value), true, value);
  }
  for (const value of blocked) {
    assert.equal(isAllowedMarkdownUri(value), false, value);
  }
});

test("预览夹具里的 onerror、javascript 与 svg 脚本不会留下", () => {
  const raw = readFileSync(join(testsDirectory, "fixtures", "unsafe-preview.html"), "utf8");
  const safe = hardenPreviewHtml(raw);
  assert.match(safe, /<table\b/i);
  assert.match(safe, /data-display="1"/);
  assert.match(safe, /data-math="RVxlcSBtY14y"/);
  assert.match(safe, /src="images\/a\.png"/);
  assert.match(safe, /href="https:\/\/example\.com\/doc"/);
  assert.match(safe, /href="mailto:editor@example\.com"/);
  assert.doesNotMatch(safe, /<script\b/i);
  assert.doesNotMatch(safe, /<iframe\b/i);
  assert.doesNotMatch(safe, /<form\b/i);
  assert.doesNotMatch(safe, /<base\b/i);
  assert.doesNotMatch(safe, /<object\b/i);
  assert.doesNotMatch(safe, /foreignObject/i);
  assert.doesNotMatch(safe, /\son[a-z]+\s*=/i);
  assert.doesNotMatch(safe, /javascript\s*:/i);
  assert.doesNotMatch(safe, /&#9;script/i);
  assert.doesNotMatch(safe, /&#106;avascript/i);
});

test("Mermaid SVG 保留 style，并去掉脚本、事件与 foreignObject", () => {
  const raw = readFileSync(join(testsDirectory, "fixtures", "unsafe-mermaid.svg"), "utf8");
  const safe = hardenSvgMarkup(raw);
  assert.match(safe, /<style\b/i);
  assert.match(safe, /\.node\{fill:#333\}/);
  assert.match(safe, /<rect\b/i);
  assert.match(safe, /<svg\b/i);
  assert.doesNotMatch(safe, /<script\b/i);
  assert.doesNotMatch(safe, /foreignObject/i);
  assert.doesNotMatch(safe, /\son[a-z]+\s*=/i);
  assert.doesNotMatch(safe, /javascript\s*:/i);
  assert.doesNotMatch(safe, /alert\(/);
});

test("GFM 表格与数学占位符经过二次剥离后仍在", () => {
  const markdown = [
    "| 特性 | 状态 |",
    "| --- | --- |",
    "| 本地转换 | ✓ |",
    "",
    "公式 $E = mc^2$",
    "",
    "[说明](https://example.com/help)",
    "",
    "[坏链接](javascript:alert(1))",
    "",
    "![图](images/a.png)",
    "",
    "![坏图](javascript:alert(2))",
    "",
    "<img src=x onerror=alert(1)>"
  ].join("\n");
  const safe = hardenPreviewHtml(marked.parse(markdown, { gfm: true, breaks: false }));
  assert.match(safe, /<table\b/);
  assert.match(safe, /data-display="0"/);
  assert.match(safe, /class="md-math"/);
  const encoded = safe.match(/data-math="([^"]*)"/);
  assert.ok(encoded);
  assert.equal(Buffer.from(encoded[1], "base64").toString("utf8"), "E = mc^2");
  assert.match(safe, /href="https:\/\/example\.com\/help"/);
  assert.match(safe, /src="images\/a\.png"/);
  assert.doesNotMatch(safe, /javascript\s*:/i);
  assert.doesNotMatch(safe, /\son[a-z]+\s*=/i);
  assert.doesNotMatch(safe, /onerror/i);
  assert.match(safe, /<img src=x>/);
});

test("预览拦截点击且不改写 PDF 用的 href", () => {
  const app = readFileSync(join(projectRoot, "web", "js", "app.js"), "utf8");
  const html = readFileSync(join(projectRoot, "web", "index.html"), "utf8");
  assert.match(app, /pointerdown/);
  assert.match(app, /auxclick/);
  assert.match(app, /preventDefault/);
  assert.equal(app.includes("removeAttribute(\"href\")"), false);
  assert.equal(app.includes("tabindex"), false);
  assert.match(app, /ArrowLeft/);
  assert.match(app, /ArrowRight/);
  assert.match(app, /aria-live", assertive \? "assertive" : "polite"/);
  assert.match(app, /aria-busy/);
  assert.match(html, /img-src data: https: http:/);
  assert.match(html, /default-src 'none'/);
  assert.match(html, /产品尚未确认去掉明文图片/);
  assert.match(html, /不得再放宽到远程脚本/);
});
