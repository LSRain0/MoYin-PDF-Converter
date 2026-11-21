# 墨印 PDF 优化计划

> 审读范围：`/workspace/pdf-converter/src/`（墨印 Inkstone PDF）  
> 约束：默认不改业务源码；本文件为可执行计划。KaTeX 公式渲染 bug、整条 Markdown→PDF 管线 bug 不由「PDF优化」实现，仅点名移交。  
> 审读日期：2026-10-14（Asia/Singapore）

---

## 现状摘要

墨印是 Win32/C++ + WebView2 单文件桌面应用：界面与渲染逻辑几乎全部在 `web/index.html`（约 74 KiB，CSS/HTML/JS 一体），Marked / DOMPurify / Mermaid / KaTeX 以 RCDATA 内嵌并由 `AddScriptToExecuteOnDocumentCreated` 注入；本地图经 `https://md-assets.local/` 由宿主拦截读盘；导出用 `PrintToPdf`。Release `dist/InkstonePdf.exe` 约 **5.7 MiB**，其中 Mermaid 自包含脚本约 **3.5 MiB**，启动时脚本注入合计约 **3.7 MiB**，`NavigateToString` 页面载荷约 **0.5 MiB**（含内联 KaTeX CSS 字体）。

产品体验已较完整（六主题、五强调色、纸张/边距、拖放+选文件、公式/图表/本地图、toast 与导出态）。主要短板在：**拖入文件丢失基目录导致相对路径图失败且提示不足**、**大文档/多 Mermaid 下 260ms 防抖仍易卡预览**、**`index.html` 单体与双消息协议拖累可维护性**、**自动化测试几乎只覆盖数学分词扩展**、**偏好不持久 / 无语法高亮等产品边界未在 UI 内显性化**。构建脚本清晰（`build.ps1` → `build-native.ps1`，`publish.ps1`，`vendor-katex.ps1`），WebView2 有 lockfile；vendor 除 KaTeX 外缺少统一版本台账与体积门禁。

中文资料夹中的 Mermaid 方案笔记与当前实现对齐（已落地完整 mermaid@11.x）；`.agents/` 目录为空，无额外代理说明。

---

## 优化项一览表

| ID | 标题 | 优先级 | 收益 | 风险 | 改动面 | 建议执行方 |
| --- | --- | --- | --- | --- | --- | --- |
| UX-01 | 拖入文件相对路径图片：原生拖放或强提示 | P0 | 高（消除「能开文不能见图」挫败） | 中（原生 DnD / WebView2 拖放 API） | `native/main.cpp`；`web/index.html` 提示文案 | 用户审批后 → **PDF管线**（宿主）+ 本角色可补 UX 文案 |
| PERF-01 | 大文档预览自适应防抖 / 图表延后渲染 | P0 | 高（编辑流畅度） | 低–中（竞态需沿用 requestId） | `web/index.html` 预览调度 | 用户审批后 → **PDF管线**（或本角色规划落地细则后交管线） |
| ARCH-01 | 拆分 `index.html` 单体（样式/逻辑/可测模块） | P0 | 高（可维护、可测） | 中（嵌入与构建链需改） | `web/`；`native/resources.rc`；`build-native.ps1` | 用户审批后 → **PDF管线**；本角色出拆分蓝图 |
| UX-02 | 导出闭环：进度文案、打开所在文件夹、失败可读 | P0 | 中高 | 低 | `web/index.html`；`native/main.cpp` ExportPdf | 用户审批后 → **PDF管线** |
| DOC-UX-01 | 产品边界写进 UI（拖放图、原始 HTML、货币 `$`） | P0 | 中（降支持成本） | 极低 | `web/index.html` 欢迎稿/旁注；可选 README | 用户审批后 → 本角色规划 + **PDF管线** 改文案 |
| PERF-02 | Mermaid 懒加载或 Tiny/按需包，降低启动体积 | P1 | 高（冷启动、内存） | 中（图表兼容面） | `native/vendor/`；宿主脚本注入；`web/` | 用户审批后 → **PDF管线**；体积方案本角色可再评 |
| PERF-03 | 启动载荷：脚本/CSS 虚拟主机或分资源 Navigate | P1 | 中（启动与 NavigateToString 上限） | 中 | `native/main.cpp` 资源服务；`resources.rc` | 用户审批后 → **PDF管线** |
| CODE-01 | 统一宿主↔网页消息协议（去掉双通道） | P1 | 中（少 bug） | 低 | `web/index.html` `handleHostMessage`；`main.cpp` Post* | 用户审批后 → **PDF管线** |
| TEST-01 | 扩展自动化：图片映射、净化配置、Mermaid 回退、消息打包 | P1 | 高（回归安全网） | 低 | `tests/`；从 html 抽可测块 | 用户审批后 → 本角色规划用例 + **PDF管线**/渲染排查实现 |
| UX-03 | 排版偏好持久化（主题/纸张/边距/色/缩放） | P1 | 中 | 低（WebView2 用户数据目录已有） | `web/index.html` localStorage | 用户审批后 → **PDF管线** |
| PROD-01 | 代码块语法高亮（离线、安全） | P1 | 中（技术手册场景） | 中（体积/净化） | vendor + `web/` 渲染链 | 用户审批后 → **PDF管线**；本角色定选型 |
| SEC-01 | 本地图路径策略：文档化 + 可选「仅文档树」开关 | P1 | 中（安全预期清晰） | 中（破坏绝对路径用法） | `main.cpp` ResolveLocalImagePath；README/UI | 用户审批后 → **PDF管线**；策略本角色定稿 |
| BUILD-01 | Vendor 版本台账 + publish 体积/哈希报告 | P1 | 中（发布可追溯） | 低 | `native/vendor/*-VERSION.txt`；`publish.ps1` | 用户审批后 → **PDF管线** / 本角色脚本草案 |
| UX-04 | 编辑体验：大文件提示、查找、常用快捷键 | P2 | 中 | 低–中 | `web/index.html` | 用户审批后 → **PDF管线** |
| ARCH-02 | `main.cpp` 拆分（COM 样板 / 应用逻辑 / 资源 IO） | P2 | 中（可读性） | 低 | `native/*.cpp/*.h`；构建脚本 | 用户审批后 → **PDF管线** |
| PROD-02 | 原始 HTML：维持禁止并强化说明，或极窄白名单 | P2 | 低–中 | 高（若放开） | DOMPurify 配置；文档 | **用户审批** 产品决策后 → **PDF管线** |
| UX-05 | 应用壳暗色模式（不影响打印纸张） | P2 | 低–中 | 低 | `web/` CSS | 用户审批后 → **PDF管线** |
| HANDOFF-K | KaTeX/公式边界与已知渲染问题 | — | — | — | `web/` math；vendor KaTeX | **渲染排查**（本计划不实施） |
| HANDOFF-P | Markdown→PDF 管线正确性/回归 bug | — | — | — | 选文件→预览→PrintToPdf 全链 | **PDF管线**（本计划不实施） |

---

## 分项说明

### UX-01 拖入文件相对路径图片：原生拖放或强提示（P0）

**问题现象**  
点击「选择文件」时宿主设置 `currentAssetDirectory_`，相对路径图可经 `md-assets.local` 加载；拖入时走 `File.text()` + `set-document-name`，`assetsMapped=false` 且 `ClearAssetMapping()`，相对路径图空白。README「当前边界」已写，但 UI 仍写「拖入文件，或点击这里选择」，成功 toast「文稿已载入」不提示图片限制。

**根因/依据**  
`importDroppedFile`（`web/index.html`）与 `OnWebMessage` 的 `set-document-name` 分支（`main.cpp`）；浏览器 DnD 不给目录路径。

**推荐做法**  
1. **首选**：宿主窗口处理文件拖放（`WM_DROPFILES` / WebView2 允许外部拖放并取路径），与「选择文件」共用 `ReadDocument` + `SetAssetMapping`。  
2. **保底（可先做）**：拖入成功时 toast/旁注：「拖入无法解析相对路径图片，含本地图请用『选择文件』」；欢迎稿与 drop-hint 同步。  
3. 拖入后若检测到 `](...png|jpg...)` 相对引用，可给一次性提示。

**验收标准**  
- 从资源管理器拖入含 `![x](images/a.png)` 的 md，预览与 PDF 出图（首选方案）；或明确错误/提示且引导选文件（保底）。  
- 选择文件路径回归不坏。

---

### PERF-01 大文档预览自适应防抖 / 图表延后渲染（P0）

**问题现象**  
每次 `input` 经 260ms 防抖触发完整 `marked → DOMPurify → 顺序 mermaid.render → katex`。多图/多公式文档编辑时预览排队、输入体感卡顿；导出路径已正确等待资源，但日常预览成本过高。

**根因/依据**  
`scheduleRender` / `requestRender` / `renderMermaidBlocks`（串行 `await mermaid.render`）。

**推荐做法**  
1. 按字符数/围栏数自适应防抖（如 &lt;20k：260ms；否则 600–1200ms）。  
2. 预览模式：Mermaid 占位「图表将在静止后渲染」或仅渲染视口附近；**导出仍全量渲染**（沿用 `forExport` + `pendingExportRequestId`）。  
3. 输入中跳过 `fitDisplayMath` 的频繁强制布局，或 rAF 合并。  
4. 保留现有 requestId 取消逻辑，避免旧 SVG 写回。

**验收标准**  
- 50+ 页、≥5 个 Mermaid 的样例：连续输入时主线程长任务明显下降；停止输入后预览正确。  
- 导出 PDF 仍含全部最新图表；快速编辑后立即导出不出现旧图。

---

### ARCH-01 拆分 `index.html` 单体（P0）

**问题现象**  
约 2.4k 行单文件（样式 ~31k、脚本 ~32k 字符），数学扩展靠 HTML 注释标记供测试抽取；主题 CSS、宿主协议、渲染管线耦合一处，评审与并行改动成本高。

**根因/依据**  
产品选择「单 HTML 嵌入」合理，但源码层不必保持单体。

**推荐做法**  
源码拆为例如：`web/styles/*.css`、`web/js/math-extensions.js`、`web/js/render.js`、`web/js/host.js`、`web/js/app.js`、`web/index.html`。`build-native.ps1`（或小脚本）在编译前拼接/内联为单一 `IDR_WEB_UI` 产物（或多项 RCDATA）。数学扩展单独文件，测试直接 `import`，去掉从 HTML 切片。  
**不**引入重型前端打包器亦可（PowerShell/Node 拼接即可）；若引入，需锁定版本并离线可用。

**验收标准**  
- `publish.ps1` 仍产出单 exe，功能烟雾通过。  
- `node --test` 不再依赖 HTML 标记切片（或标记仅作兜底）。  
- 目录职责在 README「项目结构」中更新。

---

### UX-02 导出闭环增强（P0）

**问题现象**  
导出有 busy 文案与 toast，但成功后无法一键打开文件夹；图片失败只报数量；取消与失败依赖短 toast，易被忽略。

**根因/依据**  
`ExportPdf` / `PostExportState`；前端 `export-state` 处理。

**推荐做法**  
1. 成功消息带路径；宿主可选 `explorer /select,path`（需用户审批的显式能力）。  
2. 导出按钮态区分：准备排版 / 加载图片(n) / 写入 PDF。  
3. 失败保留可复制错误码（已有 `FormatError` HRESULT）。

**验收标准**  
- 取消、成功、失败、部分图片失败四条路径文案可区分且不误报。  
- （若做打开文件夹）仅成功后触发，取消不触发。

---

### DOC-UX-01 产品边界写入 UI（P0）

**问题现象**  
边界只在 README：原始 HTML 不渲染、拖放相对图、无语法高亮、Mermaid 节点内公式不渲染、货币 `$` 启发式等。用户在应用内不可见。

**推荐做法**  
欢迎 Markdown 增加「使用提示」小节；侧栏 privacy-note 旁增加「限制说明」折叠；导出前若 `assetsMapped===false` 且正文含相对图语法，警告一次。

**验收标准**  
- 首次打开无需读 README 即可知拖放 vs 选择文件差异、HTML 不渲染、公式货币规则入口。

---

### PERF-02 Mermaid 体积策略（P1）

**问题现象**  
`mermaid.min.js` ≈ 3.5 MiB，占 exe 大半；每次文档创建注入约 3.7 MiB 脚本，冷启动与内存压力大。资料夹方案已记录 Tiny 为备选。

**推荐做法**  
1. 测 Mermaid Tiny/核心包是否覆盖目标图表（flowchart/sequence/class 等）。  
2. 或：**首屏不注入 Mermaid**，检测到 ` ```mermaid ` 再注入/执行（需虚拟资源 URL 或二次 `ExecuteScript`）。  
3. 保留完整包为 fallback 的开关仅开发用。

**验收标准**  
- Release 体积与启动到可编辑时间有基线对比表。  
- 既有验收用 flowchart LR 样例仍通过；不支持的类型有明确错误回退。

---

### PERF-03 启动载荷与资源服务方式（P1）

**问题现象**  
`NavigateToString` 塞入整页 + 内联 KaTeX CSS（~360 KiB）+ logo base64；脚本靠 DocumentCreated 巨串。存在字符串长度与解析成本；也不利于缓存与按需加载。

**推荐做法**  
对 `https://inkstone.app/`（或现有 `md-assets.local` 扩展）做 WebResourceRequested，提供 `ui.html` / `app.css` / `vendor/*.js`；用 `Navigate` 替代超大 `NavigateToString`。CSP 与 about:blank 字体问题已由 KaTeX 内联解决，换同源虚拟主机后可评估字体文件化以减小 CSS。

**验收标准**  
- 断网可用；CSP 不放宽到危险端点。  
- 启动到 `host-ready` 时间优于基线。

---

### CODE-01 统一消息协议（P1）

**问题现象**  
宿主多用 `PostWebMessageAsString` 管道格式（`document-loaded|...`）；前端同时实现 string 管道与 object `message.type` 两套分支，易漂移。

**推荐做法**  
约定单一 JSON（utf-8 / 必要字段 base64）双向协议；删掉死分支或标 `@deprecated` 并在一版内移除。手写 `JsonStringValue` 可保留，但类型表集中文档化。

**验收标准**  
- 协议表写入 README 或 `docs/host-protocol.md`。  
- 载入/导出/错误/取消仅一条代码路径。

---

### TEST-01 扩展自动化测试（P1）

**问题现象**  
仅 `tests/math-extension.test.mjs`；图片 URL 改写、DOMPurify 配置、Mermaid 失败 DOM、导出 failedImages 计数等无单测。

**推荐做法**  
抽出纯函数：`mapRelativeImageSources` 逻辑、math 已分离、mermaid 错误包装、packed message 编解码。Node 测试 + 少量 fixture markdown。不强制 UI E2E（Windows 上可另列人工烟雾清单）。

**验收标准**  
- `node --test tests/**/*.test.mjs` 覆盖上述模块；CI/本地一键。  
- 与 ARCH-01 联动后不再切片 HTML。

---

### UX-03 排版偏好持久化（P1）

**问题现象**  
每次启动回到默认典雅书卷 / A4 / 朱砂 / 72% 缩放。

**推荐做法**  
`localStorage` 读写 theme/paper/orientation/margin/accent/zoom；WebView2 用户数据目录已在 `%LOCALAPPDATA%\InkstonePdf\WebView2`。

**验收标准**  
- 杀进程重开后偏好恢复；坏数据时回退默认。

---

### PROD-01 代码语法高亮（P1）

**问题现象**  
README 明确未做；技术手册主题下代码块观感弱。

**推荐做法**  
选型轻量离线库（如 highlight.js 按语言裁剪，或 Prism 子集），在 DOMPurify **之后**对 `pre code` 加 span；严格控制允许标签/属性；评估体积增量（建议 &lt;200 KiB gzip 前）。  
若体积不可接受，仅对 `technical` 主题启用。

**验收标准**  
- 常见 js/ts/python/cpp/json 高亮；未知语言不崩溃。  
- 净化后无脚本注入；PDF 中颜色可接受（已 `ShouldPrintBackgrounds`）。

---

### SEC-01 本地图片路径策略（P1）

**问题现象**  
`ResolveLocalImagePath` 允许任意绝对路径与 `file://`（在扩展名白名单与 100 MiB 内）。对「打开恶意 md」存在读本地图片能力；同时这是 README 宣传功能。

**推荐做法**  
1. 文档/UI 写明：选择文件后，文稿可引用本机绝对路径图片。  
2. 设置项「仅允许文稿目录及子目录」（canonical 前缀校验），默认关闭以保持兼容，企业场景可默认开。  
3. 保持扩展名白名单；SVG 已当 image 返回——维持不清脚本执行即可（WebView2 图片上下文）。

**验收标准**  
- 开关测：相对/子目录允许，`C:\Windows\...` 在「仅文档树」下 404。  
- 默认行为与现网兼容。

---

### BUILD-01 Vendor 台账与发布度量（P1）

**问题现象**  
KaTeX 有 `KATEX-VERSION.txt` 与 `vendor-katex.ps1`；Marked/DOMPurify/Mermaid 仅有 LICENSE，无版本钉扎说明。`publish.ps1` 已打印 MiB，无哈希/与上次对比。

**推荐做法**  
为每个 vendor 增加 `*-VERSION.txt`；`publish.ps1` 输出 size + SHA-256；可选失败门禁（体积突增 &gt;N%）。

**验收标准**  
- 新人只读 vendor 目录可知各库版本与来源命令。

---

### UX-04 编辑体验（P2）

大文件（如 &gt;500 KiB 或 &gt;10 万字符）提示「预览已降频」；Ctrl+F 查找；Ctrl+Enter 导出。保持 textarea，不急于上完整 CodeMirror（体积大）。

### ARCH-02 拆分 main.cpp（P2）

`ComPtr` 与各类 CompletedHandler 占大量行数；可迁到 `com_ptr.h` / `webview_handlers.cpp`，`NativeApplication` 专注消息与文件。

### PROD-02 原始 HTML 策略（P2）

继续默认禁止是正确安全默认。若产品化，仅白名单 `kbd`/`sup`/`sub`/`br` 等，并单独安全评审——须 **LSRain 审批**。

### UX-05 应用壳暗色（P2）

仅 sidebar/header/canvas；`@media print` 与 `.paper-body` 保持浅色纸，避免 PDF 变黑。

---

## 建议实施顺序（依赖关系）

```text
第 0 步  用户审批本计划（尤其 P0 与产品决策项）
    │
    ├─► DOC-UX-01（文案，可与开发并行，风险最低）
    │
    ├─► UX-01 保底提示 ──► UX-01 原生拖放（PDF管线）
    │
    ├─► PERF-01（预览调度，独立性强）
    │
    ├─► UX-02（导出反馈，可与 PERF-01 并行）
    │
    ├─► ARCH-01（拆分） ──► TEST-01（测模块化）
    │         └──────────► CODE-01（协议清理更安全）
    │
    ├─► BUILD-01（随时可做）
    │
    ├─► PERF-02 / PERF-03（启动与体积；建议 ARCH 后或同期，改宿主资源服务）
    │
    ├─► UX-03 → UX-04 → UX-05（体验增强带）
    │
    ├─► PROD-01（高亮，依赖体积预算与 PERF-02 结论）
    │
    └─► SEC-01 / PROD-02（策略项，单独产品确认）
```

**并行建议**：DOC-UX-01 + BUILD-01 + UX-01 保底可一周内先交付感知；ARCH-01 作为中期结构投资，避免在单体上堆 PERF/PROD。

---

## 明确不做 / 移交项

| 项 | 说明 | 移交 |
| --- | --- | --- |
| KaTeX 渲染错误、定界符/宏/环境兼容、`trust` 命令、字体缺测 | 公式正确性与回归 | **渲染排查** |
| Mermaid 节点标签内公式不渲染 | 安全策略（`htmlLabels: false`）导致；改之需安全评审 | **渲染排查**（+ 产品确认） |
| 选文件编码、PrintToPdf 空白页、页边距与预览不一致、图片 404 逻辑错误等管线 bug | 端到端正确性 | **PDF管线** |
| 本角色直接改业务源码 | 硬约束：默认只出计划 | 待 LSRain 审批后再交实现方 |
| 放开任意原始 HTML | 高风险 | 仅 **用户审批** 后由 PDF管线做极窄白名单 |

---

## 给 LSRain 的审批摘要

建议**先做这 3 件**（均为 P0，性价比最高）：

1. **拖入文件相对路径图片（UX-01）**  
   现在「能打开、图没有」最伤信任。可先上强提示，再上原生拖放与选文件同权。

2. **大文档预览性能（PERF-01）**  
   Mermaid/公式全量跟打加重卡顿；自适应防抖 + 预览延后图表、导出仍全量，改动面集中在前端调度，风险可控。

3. **拆分 `web/index.html`（ARCH-01）**  
   不增加用户功能，但为后续高亮、协议清理、测试和体积优化打底；继续在 2400 行单体上堆功能会越来越贵。

同期低成本：**DOC-UX-01** 把 README 边界写进欢迎页/侧栏，减少误解。  
**不在本期由 PDF优化实现**：KaTeX bug、整链 PDF 管线 bug（交渲染排查 / PDF管线）。

请确认是否按上述 P0 开工，以及 UX-01 选「仅提示」还是「原生拖放」；确认后将实现任务分给对应角色。
