# 变更记录

已完成的批准项：P0（UX-01、PERF-01、ARCH-01、UX-02、DOC-UX-01）以及前端 FE-A11Y-01、FE-SEC-01、FE-HOST-FE。

未实现 PERF-02/03、CODE-01、TEST-01（除 ARCH-01 与本轮前端测试）、UX-03/04/05、PROD-*、SEC-01、BUILD-01、ARCH-02、FE-PERF-DOM，以及其他未批准的 FE-* / P1 / P2。宿主协议仍是打包字符串，没有改成 CODE-01 的完整 JSON。

KaTeX 仍通过页面占位符注入：`__INKSTONE_KATEX_CSS__` 与 `__INKSTONE_KATEX_JS__` 都在 `<!doctype html>` 之后，由 `NavigateToString` 替换。没有把 `katex.min.js` 放回 `AddScriptToExecuteOnDocumentCreated`。

## UX-01 拖入文件也能解析相对路径图片

- 宿主在顶层窗口注册 `IDropTarget` 与 `WM_DROPFILES`。WebView2 SDK 为 1.0.4078.44，`ICoreWebView2Controller4::AllowExternalDrop` 可用。
- 一旦能把拖放注册到 WebView 子窗口，就关闭页面的外部拖放，避免浏览器 `File` 拿不到目录。
- 若子窗口还不能接管，则把外部拖放交回页面。页面用 `postMessageWithAdditionalObjects` 把 `File` 交给宿主，宿主通过 `ICoreWebView2File::get_Path`（该接口自运行时 1.0.1774.30 起存在）读取绝对路径。
- 拖放与「选择文件」共用 `OpenMarkdownDocument`：`ReadDocument` + `SetAssetMapping` + `document-loaded|…|1`。
- 运行时没有路径时才退回 `File.text()`，并提示改用「选择文件」。选择文件的对话框路径保持原样。

## PERF-01 预览防抖与图表延后

- 少于 2 万字符：预览防抖 260ms；否则 600ms；达到 8 万字符或围栏很多时 1200ms。
- 输入触发的预览先放 Mermaid 占位（「图表将在停止输入后渲染」），停止输入后再绘制图表。
- 导出仍走 `requestRender(true)`，全量渲染 Mermaid，并沿用 `requestId` / `pendingExportRequestId` 丢掉过期结果。
- 预览里的公式宽度调整合并到一帧；导出前仍同步做一次。

## ARCH-01 拆开界面源码

- `web/index.html` 只保留骨架、KaTeX 占位符和拼接标记。
- 样式在 `web/styles/app.css`，脚本在 `web/js/math-extensions.js`、`host.js`、`render.js`、`app.js`。
- `web/build-ui.mjs`（`build-native.ps1` 经 `web/build-ui.ps1` 调用）拼成 `native/generated/web-ui.html`，资源表里的 `IDR_WEB_UI` 指向这一份。`publish.ps1` 仍只产出一个 EXE。
- `node --test tests/math-extension.test.mjs` 直接 import 数学扩展，不再从 HTML 注释切片。

## UX-02 导出结果说清楚

- 按钮文案依次为：正在准备排版、正在绘制图表（有 Mermaid 时）、正在加载图片（n）、正在写入 PDF。
- 成功消息带输出路径，并出现「在资源管理器中显示」。宿主只在本次导出成功后执行 `explorer /select`；取消或失败不会打开文件夹。
- 部分图片失败、取消、失败（含 HRESULT）和成功使用不同文案，状态行可选中复制。

## DOC-UX-01 边界写在界面里

- 欢迎稿增加「使用提示」：拖入与选择文件、原始 HTML 不渲染、货币 `$` 启发式、Mermaid 节点公式不排版。
- 侧栏在隐私说明旁增加可折叠的「限制说明」。
- 导出前若没有目录映射且正文含相对路径图片，警告一次。

## FE-A11Y-01 提示、导出与缩放的无障碍

- 错误提示使用 `role="alert"`、`aria-live="assertive"` 与 `aria-atomic="true"`。成功、警告和说明仍是 `role="status"` 与 `aria-live="polite"`。
- 导出按钮在进行中设置 `aria-busy="true"`，结束后设回 `false`。按钮旁有一条只给读屏用的状态，文案与按钮上的 UX-02 进度相同（正在准备排版、正在绘制图表、正在加载图片、正在写入 PDF），不另写一套说法。
- `#zoomValue` 为 `aria-live="polite"`。缩放控件是 `role="group"`。
- 强调色色块可用左右方向键移动焦点，空格仍由按钮自身选中。没有改 `tabindex`，也没有焦点陷阱。

## FE-SEC-01 净化、CSP 与预览链接

- Markdown 的 DOMPurify 配置写明禁止 `script`、`iframe`、`object`、`form`、`base`，并保留 `data-math` 与 `data-display`。没有打开原始 HTML。
- 链接允许 `http(s)`、`mailto`、`file`、`https://md-assets.local`，以及相对路径和 Windows 路径（图片在净化之后才改写成 md-assets）。`javascript:`、`data:`、`vbscript:` 与协议相对地址会被拒绝。`ALLOW_UNKNOWN_PROTOCOLS` 显式为 false。
- Mermaid SVG 仍保留 `style`。渲染后再去掉 `script`、事件属性，以及 `foreignObject` 里的 HTML。
- CSP 的 `default-src` 仍是 `'none'`。`script-src` 只保留 `'unsafe-inline'`，不放宽到远程脚本。`img-src` 里的 `http:` 按产品决定保留，页面注释里写了原因。
- 预览在 `click`、`pointerdown`、`auxclick` 上拦截链接跳转，不删除 `href`，PDF 导出仍带原来的链接。

## FE-HOST-FE 前端只有一条宿主消息路径

- 权威格式仍是打包字符串：`host-ready`、`drop-hover`、`drop-fallback`、`document-loaded`、`export-state`、`error`。
- `parseHostMessage` 把打包字符串和残留的对象消息收成同一种记录，再由 `applyParsedHostMessage` 处理载入、导出成功/取消/失败和宿主就绪。
- 已去掉按 `message.type` 分叉的第二条路径，包括会再次触发导出的 `render-result`。
- 打包字符串缺字段或类型不明时返回 `invalid`，只弹出错误提示，不当作载入或导出结果。
- 拼接顺序增加 `host-protocol.js` 与 `sanitize.js`。`node --test` 覆盖打包消息和净化夹具。
