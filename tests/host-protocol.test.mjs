// 宿主打包字符串协议。对象形态必须收成同一条记录，不能另开导出路径。
//   node --test tests/host-protocol.test.mjs

import test from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { parseHostMessage } from "../web/js/host-protocol.js";

const testsDirectory = dirname(fileURLToPath(import.meta.url));
const b64 = value => Buffer.from(String(value), "utf8").toString("base64");

function same(packed, objectForm, expected) {
  const fromPacked = parseHostMessage(packed);
  const fromObject = parseHostMessage(objectForm);
  assert.deepEqual(fromPacked, expected);
  assert.deepEqual(fromObject, fromPacked);
}

test("host-ready 只有一条路径", () => {
  same("host-ready", { type: "host-ready" }, { kind: "host-ready" });
});

test("document-loaded 携带文稿与目录映射，不保留现成 HTML", () => {
  const name = "笔记.md";
  const markdown = "# 标题\n\n正文";
  const packed = `document-loaded|${b64(name)}|${b64(markdown)}|1`;
  same(packed, {
    type: "document-loaded",
    name,
    markdown,
    path: "C:\\docs\\笔记.md",
    html: "<script>alert(1)</script>"
  }, {
    kind: "document-loaded",
    name,
    markdown,
    assetsMapped: true
  });
  const parsed = parseHostMessage({
    type: "document-loaded",
    name,
    markdown,
    html: "<p>不应直接塞进预览</p>"
  });
  assert.equal(JSON.stringify(parsed).includes("不应直接塞进预览"), false);
});

test("document-loaded 在没有目录时不标记映射", () => {
  const packed = `document-loaded|${b64("a.md")}|${b64("hi")}|0`;
  same(packed, {
    type: "document-loaded",
    name: "a.md",
    markdown: "hi",
    path: ""
  }, {
    kind: "document-loaded",
    name: "a.md",
    markdown: "hi",
    assetsMapped: false
  });
});

test("导出成功、取消、失败、部分成功与进行中共用 export-state", () => {
  const cases = [
    {
      flags: "0|1|0",
      message: "PDF 已生成：C:\\out\\a.pdf",
      path: "C:\\out\\a.pdf",
      outcome: "success",
      busy: false,
      success: true,
      cancelled: false
    },
    {
      flags: "0|0|1",
      message: "已取消导出，未写入文件。",
      path: "",
      outcome: "cancelled",
      busy: false,
      success: false,
      cancelled: true
    },
    {
      flags: "0|0|0",
      message: "PDF 生成失败。HRESULT 0x80004005。",
      path: "",
      outcome: "failed",
      busy: false,
      success: false,
      cancelled: false
    },
    {
      flags: "0|1|0",
      message: "PDF 已生成，但有图片未能加载。",
      path: "C:\\out\\a.pdf",
      outcome: "partial",
      busy: false,
      success: true,
      cancelled: false
    },
    {
      flags: "1|0|0",
      message: "正在写入 PDF…",
      path: "",
      outcome: "writing",
      busy: true,
      success: false,
      cancelled: false
    }
  ];

  for (const item of cases) {
    const packed = `export-state|${item.flags}|${b64(item.message)}|${b64(item.path)}|${item.outcome}`;
    same(packed, {
      type: "export-state",
      busy: item.busy,
      success: item.success,
      cancelled: item.cancelled,
      message: item.message,
      path: item.path,
      outcome: item.outcome
    }, {
      kind: "export-state",
      busy: item.busy,
      success: item.success,
      cancelled: item.cancelled,
      message: item.message,
      path: item.path,
      outcome: item.outcome
    });
  }
});

test("error、拖放悬停与拖放回退", () => {
  const message = "文稿读取失败。";
  same(`error|${b64(message)}`, { type: "error", message }, {
    kind: "error",
    message
  });
  same("drop-hover|1", { type: "drop-hover", hovering: true }, {
    kind: "drop-hover",
    hovering: true
  });
  assert.deepEqual(parseHostMessage("drop-hover|0"), {
    kind: "drop-hover",
    hovering: false
  });
  same("drop-fallback", { type: "drop-fallback" }, { kind: "drop-fallback" });
});

test("cli-job 解析出任务与排版选项", () => {
  const options = {
    theme: "academic",
    accent: "#315b7d",
    paper: "a4",
    orientation: "portrait",
    margin: "normal"
  };
  const name = "笔记.md";
  const markdown = "# 标题\n\n正文";
  const packed = `cli-job|7|${b64(JSON.stringify(options))}|${b64(name)}|${b64(markdown)}`;
  assert.deepEqual(parseHostMessage(packed), {
    kind: "cli-job",
    jobId: 7,
    options,
    name,
    markdown
  });
});

test("界面和 CLI 加载文稿时保留本地图标识", () => {
  const name = "笔记.md";
  const markdown = "![图](图.png)";
  const assetRevision = "2468-42";
  same(`document-loaded|${b64(name)}|${b64(markdown)}|1|${assetRevision}`, {
    type: "document-loaded",
    name,
    markdown,
    assetsMapped: true,
    assetRevision
  }, {
    kind: "document-loaded",
    name,
    markdown,
    assetsMapped: true,
    assetRevision
  });
  const packed = `cli-job|7|${b64("{}")}|${b64(name)}|${b64(markdown)}|${assetRevision}`;
  assert.equal(parseHostMessage(packed).assetRevision, assetRevision);
});

test("cli-job 缺字段、jobId 非法或 options 不是对象时标为 invalid", () => {
  const validOptions = b64(JSON.stringify({ theme: "academic" }));
  const name = b64("a.md");
  const markdown = b64("hi");
  const samples = [
    "cli-job",
    "cli-job|1",
    `cli-job|1|${validOptions}`,
    `cli-job|1|${validOptions}|${name}`,
    `cli-job|x|${validOptions}|${name}|${markdown}`,
    `cli-job|-1|${validOptions}|${name}|${markdown}`,
    `cli-job|1|${b64("{oops")}|${name}|${markdown}`,
    `cli-job|1|${b64("[1,2]")}|${name}|${markdown}`,
    `cli-job|1|${b64('"text"')}|${name}|${markdown}`,
    `cli-job|1|${b64("null")}|${name}|${markdown}`
  ];
  for (const sample of samples) {
    const parsed = parseHostMessage(sample);
    assert.equal(parsed.kind, "invalid", sample);
    assert.match(parsed.message, /无法识别/);
  }
});

test("host-ready|cli 标记无界面模式，其余形态不变", () => {
  assert.deepEqual(parseHostMessage("host-ready|cli"), { kind: "host-ready", cli: true });
  assert.deepEqual(parseHostMessage("host-ready"), { kind: "host-ready" });
  assert.deepEqual(parseHostMessage({ type: "host-ready" }), { kind: "host-ready" });
  assert.deepEqual(parseHostMessage("host-ready|other"), { kind: "host-ready" });
});

test("render-result 不是第二条导出路径", () => {
  assert.equal(parseHostMessage({
    type: "render-result",
    requestId: 4,
    html: "<p>导出</p>"
  }), null);
  const packed = parseHostMessage("render-result|4|<p>导出</p>");
  assert.equal(packed.kind, "invalid");
  assert.equal(JSON.stringify(packed).includes("导出"), false);
  assert.equal(parseHostMessage(null), null);
  assert.equal(parseHostMessage(undefined), null);
  assert.equal(parseHostMessage(1), null);
});

test("缺字段或未知类型的打包字符串标为 invalid", () => {
  const samples = [
    "",
    "   ",
    "nope",
    "document-loaded|bmFtZQ==",
    "document-loaded|bmFtZQ==|bWQ=|yes",
    "export-state|0|1|0",
    "export-state|0|1|maybe|bXNn|cGF0aA==|success",
    "drop-hover",
    "drop-hover|2",
    "error"
  ];
  for (const sample of samples) {
    const parsed = parseHostMessage(sample);
    assert.equal(parsed.kind, "invalid", sample);
    assert.match(parsed.message, /无法识别/);
    assert.notEqual(parsed.kind, "export-state");
    assert.notEqual(parsed.kind, "document-loaded");
  }
});

test("页面只保留一个宿主消息入口", () => {
  const host = readFileSync(join(testsDirectory, "../web/js/host.js"), "utf8");
  assert.match(host, /function applyParsedHostMessage/);
  assert.match(host, /parseHostMessage\(event \? event\.data : null\)/);
  assert.equal(host.includes("function handlePackedHostMessage"), false);
  assert.equal(host.includes("message.type"), false);
  assert.equal(host.includes('case "render-result"'), false);
  assert.equal(host.includes("function decodeUtf8Base64"), false);
});
