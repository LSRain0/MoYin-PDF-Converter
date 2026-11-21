// 数学公式分词扩展的回归测试（Node 内置测试运行器，无第三方依赖）：
//   node --test tests/math-extension.test.mjs
//
// 被测代码直接 import web/js/math-extensions.js，不再从 HTML 注释切片。

import test from "node:test";
import assert from "node:assert/strict";
import { mkdtempSync, readFileSync, writeFileSync } from "node:fs";
import { spawnSync } from "node:child_process";
import { createRequire } from "node:module";
import { tmpdir } from "node:os";
import { fileURLToPath } from "node:url";
import { dirname, join } from "node:path";
import { buildMathExtensions } from "../web/js/math-extensions.js";

const require = createRequire(import.meta.url);
const testsDirectory = dirname(fileURLToPath(import.meta.url));
const projectRoot = join(testsDirectory, "..");

function loadMathExtensions() {
  assert.equal(typeof buildMathExtensions, "function");
  const encodeBase64 = value =>
    Buffer.from(String(value ?? ""), "utf8").toString("base64");
  return buildMathExtensions(encodeBase64);
}

const extensions = loadMathExtensions();
const mathBlock = extensions.find(extension => extension.name === "mathBlock");
const mathInline = extensions.find(extension => extension.name === "mathInline");

const { marked } = require(join(projectRoot, "native", "vendor", "marked.umd.js"));

assert.ok(mathBlock && mathInline, "数学扩展示例必须同时导出 mathBlock 与 mathInline");
marked.use({ extensions });

const parse = markdown => marked.parse(markdown, { gfm: true, breaks: false });
const placeholders = html =>
  [...html.matchAll(/data-math="([^"]*)"/g)].map(match => match[1]);
const decode = value => Buffer.from(value, "base64").toString("utf8");

test("行内 $...$ 生成 inline 占位符并保留原文", () => {
  const html = parse("公式 $x^2 + y^2 = z^2$ 结束");
  assert.equal(placeholders(html).length, 1);
  assert.equal(decode(placeholders(html)[0]), "x^2 + y^2 = z^2");
  assert.match(html, /data-display="0"/);
  assert.match(html, /\$x\^2 \+ y\^2 = z\^2\$/);
  assert.match(html, /class="md-math"/);
});

test("独立成行的 $$...$$ 变成显示公式块", () => {
  const html = parse("$$\n\\frac{a}{b} = \\sqrt{c}\n$$");
  assert.equal(placeholders(html).length, 1);
  assert.equal(decode(placeholders(html)[0]), "\\frac{a}{b} = \\sqrt{c}\n");
  assert.match(html, /data-display="1"/);
});

test("段落中间的 $$...$$ 也能识别为显示公式", () => {
  const html = parse("前面文字\n$$\n\\sum_{i=1}^{n} i\n$$\n后面文字");
  assert.equal(placeholders(html).length, 1);
  assert.match(html, /data-display="1"/);
  assert.match(html, /前面文字/);
  assert.match(html, /后面文字/);
});

test("\\(...\\) 与 \\[...\\] 定界符可用，反斜杠不会被 Markdown 吃掉", () => {
  const inline = parse("\\( \\alpha + \\beta \\)");
  assert.equal(decode(placeholders(inline)[0]), " \\alpha + \\beta ");

  const block = parse("\\[ E = mc^2 \\]");
  assert.equal(decode(placeholders(block)[0]), " E = mc^2 ");
  assert.match(block, /data-display="1"/);
});

test("货币写法与落单 $ 不被当作公式", () => {
  const html = parse("价格 $100 与 $200 的比较");
  assert.equal(placeholders(html).length, 0);
  assert.match(html, /\$100 与 \$200/);

  const loose = parse("未闭合 $b 保持原样");
  assert.equal(placeholders(loose).length, 0);
});

test("以数字开头的公式正常识别（$0$、$2\\times2$、$120^\\circ$）", () => {
  for (const source of ["$0$", "$2\\times2$", "$120^\\circ$", "$1\\to2\\to3\\to1$", "$1872\\text{Erlangen}$"]) {
    const html = parse(`正文 ${source} 正文`);
    assert.equal(placeholders(html).length, 1, `未识别：${source}`);
    assert.equal(decode(placeholders(html)[0]), source.slice(1, -1));
  }
});

test("\\text{} 内的嵌套 $ 不会提前结束公式（括号感知）", () => {
  const source = "$=(0,0,1)\\cdot X_2=1\\times(\\text{$X_2$ 第 3 行})=(1,0,0)$";
  const html = parse(`- 乘积第 2 行 ${source}；`);
  assert.equal(placeholders(html).length, 1, "嵌套 $ 的公式应整体识别");
  assert.equal(
    decode(placeholders(html)[0]),
    "=(0,0,1)\\cdot X_2=1\\times(\\text{$X_2$ 第 3 行})=(1,0,0)"
  );
  assert.match(html, /data-display="0"/);
});

test("显示公式里 \\text{} 内嵌 $ 同样整体识别", () => {
  const html = parse("$$\\boxed{\\ \\operatorname{Tr}A=0\\ }\\qquad\\text{即 $A$ 无迹。}$$");
  assert.equal(placeholders(html).length, 1);
  assert.equal(decode(placeholders(html)[0]), "\\boxed{\\ \\operatorname{Tr}A=0\\ }\\qquad\\text{即 $A$ 无迹。}");
  assert.match(html, /data-display="1"/);
});

test("转义 \\$ 不开启公式", () => {
  const html = parse("价格 \\$5 与 $x$ 对照");
  assert.equal(placeholders(html).length, 1);
  assert.equal(decode(placeholders(html)[0]), "x");
  assert.match(html, /价格 \$5/);
});

test("行内代码与代码围栏里的 $ 不被识别", () => {
  const inlineCode = parse("代码 `$x$` 保持原样");
  assert.equal(placeholders(inlineCode).length, 0);
  assert.match(inlineCode, /<code>\$x\$<\/code>/);

  const fenced = parse("```\n$$\n不是公式\n$$\n```");
  assert.equal(placeholders(fenced).length, 0);
  assert.match(fenced, /<pre><code>/);
});

test("LaTeX 中的 \\\\ 与 & 原样传给 KaTeX", () => {
  const html = parse("$\\begin{aligned} a &= b \\\\ c &= d \\end{aligned}$");
  assert.equal(
    decode(placeholders(html)[0]),
    "\\begin{aligned} a &= b \\\\ c &= d \\end{aligned}"
  );
  // textContent 是转义后的可读原文，属性里才是原始源码。
  assert.match(html, /&amp;= b/);
});

test("未闭合公式只影响自身，后续文本仍然保留", () => {
  const html = parse("$a$ 未闭合 $b");
  assert.equal(placeholders(html).length, 1);
  assert.equal(decode(placeholders(html)[0]), "a");
  assert.match(html, /未闭合 \$b/);
});

test("$$$$ 这类空公式退化为普通文本", () => {
  const html = parse("$$$$");
  assert.equal(placeholders(html).length, 0);
});

test("表格、列表与引用中的公式同样生效", () => {
  const table = parse("| 公式 | 说明 |\n| --- | --- |\n| $E=mc^2$ | 质能方程 |");
  assert.match(table, /<td><span class="md-math"/);

  const list = parse("- 列表项 $x^2$");
  assert.match(list, /<li>列表项 <span class="md-math"/);

  const quote = parse("> 引用 $\\alpha$");
  assert.match(quote, /<blockquote>[\s\S]*class="md-math"/);
});

test("占位符携带的 base64 可无损还原（含 < > &）", () => {
  const html = parse("$a < b$ 与 $p & q$");
  const decoded = placeholders(html).map(decode);
  assert.deepEqual(decoded, ["a < b", "p & q"]);
});

test("界面拼接保留 KaTeX 占位符，且数学扩展不再依赖 HTML 切片", () => {
  const result = spawnSync(process.execPath, ["web/build-ui.mjs"], {
    cwd: projectRoot,
    encoding: "utf8"
  });
  assert.equal(result.status, 0, result.stderr || result.stdout);

  const html = readFileSync(join(projectRoot, "native", "generated", "web-ui.html"), "utf8");
  assert.equal(html.toLowerCase().startsWith("<!doctype html>"), true);
  const katexCssAt = html.indexOf("__INKSTONE_KATEX_CSS__");
  const katexJsAt = html.indexOf("__INKSTONE_KATEX_JS__");
  assert.ok(katexCssAt > 0 && katexJsAt > katexCssAt);
  assert.equal(html.includes("export function buildMathExtensions"), false);
  assert.equal(html.includes("function buildMathExtensions"), true);
  assert.equal(html.includes("function parseHostMessage"), true);
  assert.equal(html.includes("function markdownSanitizeConfig"), true);
  assert.equal(html.includes("function hardenSvgMarkup"), true);
  assert.equal(html.includes('case "render-result"'), false);
  assert.match(html, /class="zoom-controls" role="group"/);
  assert.match(html, /id="zoomValue" aria-live="polite" aria-atomic="true"/);
  assert.match(html, /id="exportButton" type="button" aria-busy="false"/);
  assert.match(html, /id="exportLive" aria-live="polite" aria-atomic="true"/);
  assert.match(html, /id="toast" role="status" aria-live="polite" aria-atomic="true"/);
  assert.match(html, /default-src 'none'/);
  assert.match(html, /img-src data: https: http:/);
  assert.match(html, /__INKSTONE_KATEX_JS__/);
  assert.equal(html.includes("/*__INKSTONE_APP_CSS__*/"), false);
  assert.equal(html.includes("/*__INKSTONE_APP_JS__*/"), false);
  assert.equal(html.includes("INKSTONE-MATH-EXTENSION-START"), false);

  const scripts = [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)];
  assert.ok(scripts.length >= 2);
  const appScript = scripts[scripts.length - 1][1];
  const directory = mkdtempSync(join(tmpdir(), "inkstone-ui-"));
  const scriptPath = join(directory, "app.js");
  writeFileSync(scriptPath, appScript, "utf8");
  const check = spawnSync(process.execPath, ["--check", scriptPath], { encoding: "utf8" });
  assert.equal(check.status, 0, check.stderr || check.stdout);
});

test("分词器直接调用时返回预期的 token 结构", () => {
  assert.deepEqual(
    mathInline.tokenizer("$a_1$ 剩余"),
    { type: "mathInline", raw: "$a_1$", text: "a_1", display: false }
  );
  assert.equal(mathInline.tokenizer("价格 $100"), undefined);
  assert.deepEqual(
    mathBlock.tokenizer("$$\nx\n$$\n"),
    { type: "mathBlock", raw: "$$\nx\n$$\n", text: "x\n", display: true }
  );
  assert.equal(mathBlock.tokenizer("\\frac{a}{b}"), undefined);
});
