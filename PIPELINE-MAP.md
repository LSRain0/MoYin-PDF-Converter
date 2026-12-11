# Inkstone PDF（墨印）MD→PDF Pipeline Map

Read-only investigation for PDF管线 maintainers. No large refactors performed.
Generated: 2026-10-14 (Asia/Singapore).
Updated: 2026-10-14 — KaTeX inject fix verified in source (page placeholders; not DocumentCreated).
Updated: 2026-11-21 — CLI-01 至 CLI-08 已实现：`convert` 子命令、消息表新增 `cli-job` / `export-failed`、`export-pdf` 增字段，见 2.2 与 2.4 节。

## Executive summary

| Item | Location / finding |
| --- | --- |
| Product | Windows Win32/C++ + WebView2 host; UI in `web/index.html` |
| Native entry | `wWinMain`（命令行分流）→ 界面模式 `CreateMainWindow` / CLI 模式隐藏窗口 → `InitializeWebView` (`native/main.cpp`) |
| UI / parse / preview | `web/index.html`: Marked → DOMPurify → Mermaid → KaTeX → `#preview` |
| PDF export | Web: `requestRender(true)` → `postToHost({type:"export-pdf"})`; Native: `OnWebMessage` → UI 模式 `ExportPdf`（保存对话框）/ CLI 模式 `PrintPdfTo`（`cli-job` 指定路径）→ `ICoreWebView2_7::PrintToPdf` |
| CLI | `convert <输入...> [选项]`：隐藏 `WS_POPUP` 窗口 + `WebView2-Cli` 用户数据目录，队列复用同一 WebView，看门狗覆盖单文件超时与 30 秒启动超时；退出码 0-7 见 README「命令行用法」 |
| KaTeX | Vendored `native/vendor/katex.min.{js,css}` (0.16.45); fonts base64-inlined via `vendor-katex.ps1`; **JS page-injected** via `__INKSTONE_KATEX_JS__` (not DocumentCreated); CSS via `__INKSTONE_KATEX_CSS__`; both tokens replaced before `NavigateToString` |
| Samples | On-disk dir `src/素材/` (UTF-8 name corrupted on this Linux box; zip recovers correctly). Built-in `sampleMarkdown` in `index.html` covers 中文 + 公式 |
| Tests | `node --test tests/math-extension.test.mjs` → **16/16 pass** (Node v20.19.2) |
| Hard blocker here | Box is Linux; cannot run `dist/InkstonePdf.exe` / MinGW Win32 build end-to-end |

Report path: `/workspace/pdf-converter/PIPELINE-MAP.md`

---

## 1. Project layout (src/)

```
src/
  web/index.html              # Full UI + MD render + export orchestration
  native/main.cpp             # Win32 host, WebView2, message bridge, PrintToPdf
  native/resources.h / .rc    # IDR_* RCDATA embeds UI + vendor scripts
  native/vendor/              # marked, purify, mermaid, katex (+ licenses)
  native/generated/           # WebView2.h, WebView2Loader.dll (from NuGet restore)
  build.ps1 → build-native.ps1
  publish.ps1 → dist/InkstonePdf.exe
  vendor-katex.ps1            # Regen inlined KaTeX CSS (manual, not daily build)
  tests/math-extension.test.mjs
  素材/                       # Sample MD + PNGs (see §4)
  Assets/                     # ICO + brand PNG
```

Build (Windows only):

- Dev: `.\build.ps1` → `build-native.ps1` (Debug default) → `native/build/InkstonePdf.exe`
- Release: `.\publish.ps1` → `dist/InkstonePdf.exe` (~5.7 MiB single file)
- Needs: .NET 8 SDK (NuGet WebView2 only), MinGW-w64 `g++` + `windres`

---

## 2. Export path (full trace)

### 2.1 Startup / injection

1. `wWinMain` → COM init → `NativeApplication::CreateMainWindow` → `InitializeWebView`.
2. Extract embedded `WebView2Loader.dll` (`IDR_WEBVIEW2_LOADER`) to local AppData; create environment + controller.
3. Register:
   - `add_WebMessageReceived` → `OnWebMessage`
   - `AddWebResourceRequestedFilter("https://md-assets.local/*", IMAGE)` → `OnWebResourceRequested`
4. `AddScriptToExecuteOnDocumentCreated` concatenates vendor JS **only** (order matters; KaTeX intentionally omitted):
   - `IDR_MARKED_JS` → `IDR_DOMPURIFY_JS` → `IDR_MERMAID_JS`
5. On script success: load `IDR_WEB_UI` (`web/index.html`), replace tokens:
   - `__INKSTONE_BRAND_LOGO__` → `data:image/png;base64,...`
   - `__INKSTONE_KATEX_CSS__` → contents of `IDR_KATEX_CSS` (fonts already inlined)
   - `__INKSTONE_KATEX_JS__` → contents of `IDR_KATEX_JS` (must land in a standards-mode page after DOCTYPE)
6. `NavigateToString(page)` → document parses with DOCTYPE → CSS1Compat; KaTeX runs from the in-page `<script>` placeholder.

### 2.2 Message bridge

**Web → Host** (`postToHost` / `chrome.webview.postMessage` JSON objects):

| `type` | Purpose |
| --- | --- |
| `ready` | UI booted; host replies `host-ready` (CLI mode: `host-ready\|cli`) |
| `select-file` | Open file dialog → `SelectMarkdownFile` |
| `set-document-name` | Dropped file (no dir mapping); clears asset mapping |
| `export-pdf` | Trigger save dialog + `PrintToPdf` (fields: `jobId`, `paper`, `landscape`, `margin`, `failedImages`, `failedFormulas`, `failedDiagrams`) |
| `export-failed` | CLI only: render pipeline threw; fields `jobId`, `messageBase64` |

**Host → Web** (`PostWebMessageAsString`, pipe-packed UTF-8 base64):

| Prefix | Payload |
| --- | --- |
| `host-ready` | Handshake |
| `host-ready\|cli` | Handshake, CLI mode: page skips the welcome render and waits for `cli-job` |
| `document-loaded\|nameB64\|mdB64\|1\|assetRevision` | File opened with its local image mapping |
| `cli-job\|jobId\|optionsB64\|nameB64\|markdownB64\|assetRevision` | CLI only. Apply print options, load the document, and export |
| `export-state\|busy\|success\|cancelled\|msgB64` | Export progress / result |
| `error\|msgB64` | Failure toast |

Web also has a JSON object handler path (`handleHostMessage`) for `document-loaded` / `render-result` / `export-state` (legacy / alternate); live path for file open uses packed strings.

`cli-job` 的 `optionsB64` 是 `{"theme":…,"accent":"#rrggbb","paper":…,"orientation":…,"margin":…}` 的 Base64；取值与界面 `<option value>` 一致，非法值由宿主在参数解析阶段拒绝。`jobId` 自增，宿主用它丢弃超时后的迟到回应。CLI 模式下宿主忽略 `select-file`、`open-dropped-file`、`reveal-export`、`set-document-name`。

### 2.3 Markdown → preview

Key web functions:

| Function | Role |
| --- | --- |
| `scheduleRender` / `requestRender(forExport)` | Debounced preview; export sets busy + waits assets |
| `renderMarkdown` | Marked parse → DOMPurify → `mapRelativeImageSources` → Mermaid → KaTeX |
| `buildMathExtensions` / `installMathExtensions` | Marked tokenizers for `$…$`, `$$…$$`, `\(...\)`, `\[…\]` |
| `renderMathElements` | Replace `.md-math` + ` ```math ` fences with `katex.render` |
| `renderMermaidBlocks` | `mermaid.render` → SVG (strict, `htmlLabels: false`) |
| `mapRelativeImageSources` | Include the document's `assetRevision` in local image URLs so the WebView loads each document's own assets |
| `waitForPreviewAssets` | Wait for images (15s), KaTeX fonts, `fonts.ready`, and two frames before measuring print formulas |
| `fitDisplayMath` / `fitDisplayMathForPrint` | Fit wide formulas to the interactive preview or to the printed content width at 100% zoom |

Pipeline order inside `renderMarkdown`:

```
editor.value
  → marked.parse (+ math extensions → <span class="md-math" data-math=b64>)
  → DOMPurify (ADD_ATTR: data-math, data-display; raw HTML stripped by profile)
  → mapRelativeImageSources
  → renderMermaidBlocks (async)
  → renderMathElements (katex.render; trust:false)
  → preview.innerHTML + fitDisplayMath
```

### 2.4 PrintToPdf trigger

1. User clicks **导出 PDF** → `requestRender(true)`. CLI mode: host sends `cli-job`, page applies options and calls the same `requestRender(true)`.
2. Re-render current editor markdown into `#preview`.
3. `await waitForPreviewAssets()` → counts of failed images / formulas / diagrams. The two rAF waits go through `nextFrame()` (rAF racing a 100 ms timer), so a hidden window cannot stall the export.
4. `postToHost({ type: "export-pdf", jobId, paper, landscape, margin, failedImages, failedFormulas, failedDiagrams })`. A thrown pipeline error posts `export-failed` instead.
5. Native `OnWebMessage`:
   - UI mode → `ExportPdf`: `GetSaveFileNameW` (cancel → `export-state|0|0|1|`) then `PrintPdfTo(...)`
   - CLI mode → `PrintPdfTo(currentJobOutput, ...)` directly, matched by `jobId`
6. `PrintPdfTo` prints to `<name>.pdf.inkstone-tmp`, then `MoveFileExW(MOVEFILE_REPLACE_EXISTING)`; failures and timeouts remove the temp file. UI mode posts `export-state`; CLI mode records the result (code 0 / 1 / 4 / 7) and starts the next queued job.
7. Host posts `export-state`; web `finishExportState` / toast.

Print CSS: `@media print` hides chrome (header/sidebar/toolbar); paper frame `zoom: 1`.

CLI 状态机（`NativeApplication`）：预检（通配符展开、绝对化、输入/输出校验，失败码 3/4，同名输出冲突码 2）→ 隐藏 `WS_POPUP` 窗口 + 独立用户数据目录 `WebView2-Cli` → 队列逐个执行 → 看门狗（单文件 `--timeout`，30 秒启动超时；超时后重新导航页面再取下一个）→ 汇总输出与退出码。

### 2.5 Local images

- Filter: `https://md-assets.local/image?path=…`
- Native resolves under `currentAssetDirectory_` (parent of selected MD); supports relative, absolute Windows paths, `file://`
- Formats: PNG/JPEG/GIF/WebP/BMP/SVG/ICO/AVIF; max 100 MiB
- **Drag-drop** clears mapping (`set-document-name`) → relative images will not load (documented boundary)

---

## 3. KaTeX loading

| Piece | Detail |
| --- | --- |
| Version | 0.16.45 (`native/vendor/KATEX-VERSION.txt`) |
| Files | `native/vendor/katex.min.js`, `katex.min.css` (woff2 fonts inlined as `data:font/woff2;base64,…`) |
| Why inline | `NavigateToString` → `about:blank`; relative `url(fonts/…)` would fail |
| Regen | `vendor-katex.ps1 -KatexDistDirectory <package/dist>` (not part of daily build) |
| Resource IDs | `IDR_KATEX_JS` 207, `IDR_KATEX_CSS` 208 (`resources.h` / `resources.rc`) |
| Injection | CSS via `__INKSTONE_KATEX_CSS__` in `<style>`; JS via `__INKSTONE_KATEX_JS__` in `<script>` — both `ReplaceToken` before `NavigateToString`. DocumentCreated bundle is Marked + DOMPurify + Mermaid only |
| CSP | `font-src data:;` allows inlined fonts |
| Runtime | `window.katex.render(..., { displayMode, throwOnError:true, strict:"ignore", trust:false, output:"htmlAndMathml" })` |
| Export wait | Explicit `document.fonts.load` for KaTeX_* faces before PrintToPdf |

Related math tokenizer lives in `index.html` between `INKSTONE-MATH-EXTENSION-START/END`; tests extract that block verbatim.

**Root cause / fix:** `AddScriptToExecuteOnDocumentCreated` can run while the document is still `about:blank`/quirks. KaTeX checks `document.compatMode` and permanently disables `katex.render` if not `CSS1Compat`. Fix: keep KaTeX out of DocumentCreated; inject JS (and CSS) through page placeholders after DOCTYPE so the first parse is standards mode. `vendor-katex.ps1` comments document the same constraint.

---

## 4. Sample materials

### 4.1 Folder `素材/` (under `src/`)

Canonical names (from `PDF-Converter-snapshot.zip` UTF-8 listing; on-disk `ls` may show mojibake on this Linux box):

| Path | Role | 公式 | 图 | 中文 | Mermaid |
| --- | --- | --- | --- | --- | --- |
| `src/素材/Mermaid-flowchart-LR-显示可行性方案.md` | Design/spec doc with mermaid fence examples | No | No (text only) | Yes | Yes (discussed / fenced) |
| `src/素材/墨印.png` | Brand/screenshot PNG | — | Asset | — | — |
| `src/素材/墨印_v2.png` | Brand/screenshot PNG | — | Asset | — | — |
| `src/素材/ChatGPT Image 2026年7月21日 23_18_05.png` | Sample image | — | Asset | filename 中文 | — |

**Coverage gap (素材/):** the only sample `.md` under `素材/` does **not** exercise formulas or `![…](…)` image embeds. For 公式/图/中文 regression, use:

1. Built-in `sampleMarkdown` in `web/index.html` (中文 + `$…$` + `$$…$$` + table/code; **no** local image / mermaid), and/or
2. Dedicated fixture `src/tests/fixtures/regression.md` (+ sibling `墨印.png` / other PNGs) covering KaTeX + mermaid + CJK + images.

Recovered clean copies (for inspection): `/tmp/inkstone-samples/` (extracted from zip during this mapping).

### 4.2 Encoding note

Zip stores `素材\…` as UTF-8. Extracted tree under `/workspace/pdf-converter/src/` has corrupted directory/file bytes (GBK/UTF-8 mismatch). Prefer zip listing or `/tmp/inkstone-samples/` when scripting on Linux; on Windows the paths should display correctly if the archive was extracted with UTF-8.

---

## 5. Automated tests

```bash
cd <project root>
node --test "tests/*.test.mjs"
```

**Result (2026-11-21, Node v24): 34 pass, 0 fail** across `math-extension` / `host-protocol` / `sanitize`（`host-protocol` 含 `cli-job` 与 `host-ready|cli` 用例）。

Windows 专属测试（需 WebView2 Runtime）：

```powershell
.\tests\run-native-tests.ps1   # 参数解析单元测试，85 项检查
.\tests\cli-smoke.ps1          # 命令行端到端冒烟，28 项用例
```

Scope: the Node tests cover the math tokenizer, the packed-string host protocol and the DOMPurify profile only. They do **not** run KaTeX, Mermaid, WebView2, or PrintToPdf; the two PowerShell suites cover those paths on Windows.

Note: glob form `node --test 'tests/**/*.test.mjs'` failed to resolve on the original box; use the explicit glob `tests/*.test.mjs` from the project root.

---

## 6. Regression checklist (manual, Windows)

### Prep

1. On Windows x64 with WebView2 Runtime (target: **LSRain-LAPTOP** when connected): `.\publish.ps1` → `dist/InkstonePdf.exe`. Do **not** attempt the EXE on the Linux box.
2. Use fixture `src/tests/fixtures/regression.md` (sibling images include `墨印.png` in the same folder). It covers:
   - CJK body text and headings
   - Inline `$…$`, display `$$…$$`, `\(...\)`, `\[…\]`, optional ` ```math `
   - `![…](墨印.png)` relative image
   - One ` ```mermaid ` flowchart with Chinese labels
3. Pass criteria below assume **选择文件** (not drag-drop) so relative images resolve.
4. Status: full publish + GUI export **not run yet** (LSRain-LAPTOP currently disconnected).

### Repro steps

1. Launch `InkstonePdf.exe`.
2. Click drop zone → select the regression `.md`.
3. Confirm preview: CJK glyphs, formulas via `katex.render` (not raw `$…$` / quirks math-error), image visible, Mermaid as SVG (not code block).
4. Change theme / paper / margin once; preview updates.
5. Click **导出 PDF** → save beside the source → open PDF in a viewer.

### Pass criteria

| Area | Pass |
| --- | --- |
| 中文 | Headings/body readable; no tofu (□); serif/sans CJK fonts render |
| 公式 | Inline + display use **`katex.render`** (typeset HTML/MathML), **not** raw `$…$` / source text; no permanent `.math-error` from quirks/`compatMode` (DocumentCreated inject bug); supported cmds OK; wide formulas shrink, not clipped; unsupported cmds show source + toast count |
| 图 | Local PNG appears in preview **and** PDF; no “N 张图片加载失败” when file exists |
| Mermaid | SVG chart in preview/PDF; Chinese labels present; failure shows error + source fallback, does not block rest of doc |
| Export | Toast “PDF 已生成”; file non-empty; print layout has no app chrome |

### Negative / boundary (optional)

- Drag-drop same md → relative images fail (expected).
- Currency `$100 与 $200` stays literal (not formula).
- Cancel save dialog → export busy clears without error toast storm.

---

## 7. Risks / blockers

| Risk | Impact |
| --- | --- |
| **Linux box cannot run Win32 EXE / MinGW native build** | Full UI + PrintToPdf regression requires a Windows machine or CI agent |
| Sample md lacks 公式/图 embeds | Easy to think `素材/` is enough; it is not for KaTeX/image export |
| On-disk `素材/` name mojibake on Linux | Scripts using `ls` paths may break; use zip UTF-8 names or `/tmp/inkstone-samples` |
| KaTeX / Mermaid only unit-tested at tokenizer layer | Visual PDF regressions are manual |
| Drag-drop vs select-file image mapping | Support tickets if users only drag |
| Mermaid node-label math not rendered (`htmlLabels: false`) | Documented product boundary |
| `trust: false` on KaTeX | `\href` / `\includegraphics` show as errors by design |
| Single-file EXE embeds large Mermaid (~3.5 MiB JS) | Size / memory; already accepted tradeoff |
| KaTeX inject fix merged in tree; **Windows visual verification pending** | Source fix verified (placeholders + DocumentCreated without KaTeX). Remaining risk: confirm on LSRain-LAPTOP via publish + `tests/fixtures/regression.md` preview/export when connected |

---

## 8. Optimization TODOs (do not implement now)

1. Fixture `tests/fixtures/regression.md` (+ images) already present; wire Windows manual steps / CI README when LSRain-LAPTOP can run publish.
2. Fix/normalize `素材/` encoding in the snapshot so Linux tools see UTF-8 names.
3. Expand automation: smoke-parse mermaid fences; optional headless KaTeX render checks (still no PrintToPdf without WebView2).
4. Consider lighter Mermaid subset / lazy load to shrink EXE (product decision).
5. Syntax highlighting for code blocks (README lists as missing).
6. Clarify or improve drag-drop relative image UX (e.g. warn when mapping cleared).
7. KaTeX inject patch is in tree (`math-extension` 16/16). Remaining: Windows checklist on LSRain-LAPTOP; keep further changes localized to math/render path.

---

## 9. Key file → symbol cheat sheet

| File | Symbols |
| --- | --- |
| `native/main.cpp` | `wWinMain`, `NativeApplication`, `InitializeWebView`, `OnWebMessage`, `OnWebResourceRequested`, `SelectMarkdownFile`, `ExportPdf`, `PostExportState`, `PrintCompletedHandler` |
| `web/index.html` | `postToHost`, `requestRender`, `renderMarkdown`, `buildMathExtensions`, `renderMathElements`, `renderMermaidBlocks`, `mapRelativeImageSources`, `waitForPreviewAssets`, `handleHostMessage` / `handlePackedHostMessage` |
| `native/resources.rc` | Embeds UI + vendor into EXE |
| `vendor-katex.ps1` | Font inlining for about:blank |
| `tests/math-extension.test.mjs` | Tokenizer regression (shares HTML marked block) |
