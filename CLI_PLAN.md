# 墨印 PDF 命令行调用功能实施计划

编写日期：2026-11-21
依据：当前工作区的 `native/main.cpp`（2418 行）、`web/js/*`、`build-native.ps1`、`README.md`、`CHANGELOG.md`、`PIPELINE-MAP.md`。
状态：待审批，尚未改动任何代码。

---

## 1. 目标与范围

### 1.1 目标

让 `InkstonePdf.exe` 可以不经界面、不弹对话框地把 Markdown 转成 PDF，供终端、批处理、CI 和其他程序调用：

```powershell
InkstonePdf.exe convert 笔记.md -o 笔记.pdf --theme academic --paper a4
```

转换结果必须与在界面里点「导出 PDF」逐像素同源：同一份页面、同一条渲染管线（Marked → DOMPurify → Mermaid → KaTeX → `PrintToPdf`）。

### 1.2 范围内

| 编号 | 内容 |
| --- | --- |
| CLI-01 | 命令行参数解析、`--help`、`--version` |
| CLI-02 | 带路径启动时在界面中打开文稿（`InkstonePdf.exe 笔记.md`） |
| CLI-03 | 无界面转换：`convert` 子命令，单文件 |
| CLI-04 | 排版选项：主题、强调色、纸张、方向、页边距 |
| CLI-05 | 控制台输出、退出码、`--json` 结果 |
| CLI-06 | 批量转换（多输入、通配符、`--out-dir`），复用一个 WebView |
| CLI-07 | 超时看门狗与 `--strict` |
| CLI-08 | 自动化测试与文档 |

### 1.3 范围外（本次不做）

- 标准输入读入 Markdown（`-`）、监听文件变化自动重转（`--watch`）。放在第 9 节「后续可选」。
- 自定义 CSS、页眉页脚、页码。界面本身没有这些能力，CLI 不先于界面增加。
- 把宿主协议改成完整 JSON（`CODE-01`）、拆分 `main.cpp`（`ARCH-02`）。这两项在 `OPTIMIZATION_PLAN.md` 里未获批准，本计划只做最小新增，不顺带重构。
- 跨平台。产品仍是 Windows x64 + WebView2。

---

## 2. 现状中与 CLI 直接相关的事实

| # | 事实 | 位置 | 对 CLI 的影响 |
| --- | --- | --- | --- |
| F1 | `wWinMain` 丢弃了命令行参数 | `native/main.cpp:2382` | 需要用 `CommandLineToArgvW(GetCommandLineW())` 取参数 |
| F2 | 以 `-mwindows` 链接，属于 GUI 子系统 | `build-native.ps1` | 进程没有控制台；交互式终端不会等待它结束。见第 4.1 节 |
| F3 | `pendingOpenPath_` 已存在，页面 `ready` 后会自动打开 | `main.cpp:1406` | CLI-02 几乎只差「把参数填进去」 |
| F4 | `ExportPdf` 一上来就弹 `GetSaveFileNameW` | `main.cpp:1885` | 必须把「选路径」与「打印」拆开 |
| F5 | 排版设置（主题、强调色）只存在于页面 DOM，宿主不知道 | `web/js/app.js:101`、`web/index.html:66-115` | 需要一条宿主 → 页面的「应用设置」消息 |
| F6 | 页面的 `export-pdf` 消息只带 `failedImages`；公式、图表失败数只进了提示条 | `web/js/render.js:414-439` | CLI 要报告这些数，需要扩充消息字段 |
| F7 | 导出前等待两帧 `requestAnimationFrame` | `web/js/render.js:528` | 隐藏的 WebView 里 rAF 可能不触发，导出会永远挂起。见第 4.3 节 |
| F8 | 所有启动错误走 `MessageBoxW` | `main.cpp:2238` | CLI 模式下会卡住自动化流程，必须改道到 stderr |
| F9 | 渲染组件载入失败、渲染异常只走页面提示条，不回传宿主 | `render.js:445` 的 `catch` | CLI 需要页面把失败回传 |
| F10 | 页面启动时载入欢迎稿并渲染一次 | `app.js:289` | CLI 模式应跳过，省掉一次无用渲染 |
| F11 | WebView2 用户数据目录固定为 `%LOCALAPPDATA%\InkstonePdf\WebView2` | `main.cpp:1162` | 同一目录下环境选项不一致会导致创建失败，CLI 要用独立目录 |
| F12 | 宿主的 JSON 取值是按键名子串查找的简易实现 | `main.cpp:722-808`、`934` | 新增字段保持扁平、键名不互为子串即可，不必引入 JSON 库 |

工作区另有两点需要先处理，见第 10 节的待确认问题：根目录有大量未提交改动；`src/` 是一份与根目录几乎相同的未跟踪副本。

---

## 3. 命令行界面设计

### 3.1 调用形式

```text
InkstonePdf.exe                                 打开界面（现有行为，不变）
InkstonePdf.exe <文件>                          打开界面并载入该文稿          [CLI-02]
InkstonePdf.exe convert <输入...> [选项]        无界面转换                    [CLI-03/06]
InkstonePdf.exe --help | -h | /?                打印帮助
InkstonePdf.exe --version | -V                  打印版本
```

选择子命令 `convert` 而不是「有 `-o` 就无界面」的隐式规则，原因是：`InkstonePdf.exe 文件.md` 要留给「打开方式」和拖到图标上，这两种入口由资源管理器发起，只会传一个路径。

### 3.2 `convert` 选项

| 选项 | 取值 | 默认 | 说明 |
| --- | --- | --- | --- |
| `-o, --output <路径>` | 文件路径 | 输入同目录、同名 `.pdf` | 仅单输入可用 |
| `--out-dir <目录>` | 目录 | 各输入所在目录 | 多输入时使用，不存在则创建 |
| `--theme <名称>` | `classic` `minimal` `academic` `business` `editorial` `technical` | `classic` | 对应界面六种文档样式 |
| `--accent <颜色>` | `cinnabar` `turquoise` `indigo` `rosewood` `amber`，或 `#rrggbb` | `cinnabar` | 对应朱砂、松石、靛青、紫檀、琥珀 |
| `--paper <规格>` | `a4` `letter` | `a4` | |
| `--orientation <方向>` | `portrait` `landscape` | `portrait` | `--landscape` 为简写 |
| `--margin <档位>` | `normal` `narrow` `wide` | `normal` | |
| `--no-overwrite` | 开关 | 关（默认覆盖） | 输出已存在时该文件判失败 |
| `--strict` | 开关 | 关 | 有图片、公式、图表未能渲染时判失败 |
| `--timeout <秒>` | 正整数 | `120` | 单个文件的上限 |
| `--json` | 开关 | 关 | stdout 只输出一行 JSON 结果 |
| `-q, --quiet` | 开关 | 关 | 只输出错误 |

取值与 `web/index.html` 里 `<option value>` 完全一致，页面可以直接赋值，不需要映射表（强调色的五个名字除外）。

解析规则：

- 支持 `--key value` 与 `--key=value`；短选项只有 `-o -q -h -V`。
- `--` 之后全部视为输入路径，用于以 `-` 开头的文件名。
- 未知选项、缺少取值、非法取值一律按用法错误处理（退出码 2），并在 stderr 给出一行原因加「使用 --help 查看用法」。不做模糊匹配，不静默忽略。
- 输入扩展名沿用 `IsMarkdownPath`：`.md`、`.markdown`、`.txt`。
- cmd 不展开通配符，程序自己用 `FindFirstFileW` 展开 `*` 和 `?`（只展开文件名部分，不递归）。
- 相对路径按当前工作目录用 `std::filesystem::absolute` 解析。

### 3.3 退出码

| 码 | 含义 |
| --- | --- |
| 0 | 全部成功 |
| 1 | 转换失败（渲染异常、`PrintToPdf` 失败、批量中任一文件失败） |
| 2 | 用法错误 |
| 3 | 输入不存在、不可读或扩展名不支持 |
| 4 | 输出不可写（目录无法创建、文件被占用、`--no-overwrite` 命中） |
| 5 | WebView2 Runtime 缺失或初始化失败 |
| 6 | 超时 |
| 7 | `--strict` 下有内容未能渲染（PDF 已写出） |

批量时：全部成功为 0；否则取第一个失败文件的码，其余文件照常继续处理。

### 3.4 输出格式

默认（人读，逐文件一行，写 stdout；错误写 stderr）：

```text
[1/3] 笔记.md → D:\文档\笔记.pdf  (184 KB, 1.3s)
[2/3] 报告.md → D:\文档\报告.pdf  (2 张图片未加载)
[3/3] 缺失.md  失败：文件不存在
完成：2 成功，1 失败
```

`--json`（一行，UTF-8，供程序解析）：

```json
{"ok":false,"results":[{"input":"D:\\文档\\笔记.md","output":"D:\\文档\\笔记.pdf","status":"success","failedImages":0,"failedFormulas":0,"failedDiagrams":0,"bytes":188416,"elapsedMs":1310},{"input":"D:\\文档\\缺失.md","output":"","status":"failed","code":3,"message":"文件不存在"}]}
```

`status` 取值：`success`、`partial`（写出了 PDF 但有内容未渲染）、`failed`。

---

## 4. 关键技术决策

### 4.1 控制台输出：保持单一 GUI 子系统 EXE

问题：GUI 子系统进程在 cmd / PowerShell 里交互运行时，终端不等它结束，也没有自动连上的 stdout。

| 方案 | 做法 | 优点 | 缺点 |
| --- | --- | --- | --- |
| **A（推荐）** | 仍是一个 `-mwindows` 的 EXE；CLI 模式下，标准句柄已被重定向就直接写，否则 `AttachConsole(ATTACH_PARENT_PROCESS)` | 保住「发布包只有一个 EXE」；被脚本、CI、其他程序以子进程调用时行为完全正常 | 在终端里手敲时提示符会先回来，输出随后才出现；需要用 `Start-Process -Wait` 或 `start /wait` 才能同步 |
| B | 改成控制台子系统 | 终端体验正常 | 双击启动会闪出黑色控制台窗口，不可接受 |
| C | 另发一个控制台子系统的小启动器 `inkstone.exe`，转调主程序并透传输出与退出码 | 两种体验都正常 | 发布物变成两个文件，与 README 的承诺冲突 |

决定采用 A。CLI 的主要用户是脚本和其他程序，这些场景下 A 没有缺陷。若之后手敲体验的反馈多，再按 C 追加启动器，A 的代码不需要改（见第 9 节）。

各调用环境下 A 的实际行为，需写进 README：

| 环境 | 是否等待结束 | 能否拿到退出码 |
| --- | --- | --- |
| `.bat` / `.cmd` 脚本内 | 是 | 是，`%ERRORLEVEL%` |
| cmd 手敲 | 否，需 `start /wait InkstonePdf.exe convert ...` | 加 `start /wait` 后可以 |
| PowerShell 手敲 | 否，需 `Start-Process -Wait -PassThru`，或接管道 `... \| Out-Host` | 是，`$LASTEXITCODE` 或 `.ExitCode` |
| Python `subprocess`、Node `child_process`、CI 步骤 | 是 | 是 |

输出编码：写入真实控制台时用 `WriteConsoleW`（中文不受代码页影响）；写入管道或文件时输出不带 BOM 的 UTF-8。用 `GetFileType` / `GetConsoleMode` 区分两种情况。

### 4.2 无界面宿主窗口

WebView2 的控制器必须挂在一个 HWND 上。CLI 模式创建一个**从不显示的顶层窗口**（不调 `ShowWindow`，样式 `WS_POPUP`，尺寸 1280×900），不注册拖放，不设置图标。

不首选 `HWND_MESSAGE` 消息窗口：它没有尺寸概念，Mermaid 依赖布局测量（`getBBox`）时风险更大。它作为第 5 节技术验证里的备选。

`ResizeWebView` 在 CLI 模式下给控制器固定的 1280×900 边界，保证页面有非零视口。打印版式由 `PrintToPdf` 的纸张设置决定，与这个尺寸无关。

### 4.3 隐藏状态下的渲染节流（本计划最大的技术风险）

Chromium 对不可见页面会暂停 `requestAnimationFrame` 并节流定时器。`waitForPreviewAssets` 里连等两帧 rAF（F7），在隐藏窗口里很可能永不返回。三层应对，全部实施：

1. **宿主**：CLI 模式下在创建环境之前设置进程环境变量 `WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS`，值为 `--disable-background-timer-throttling --disable-renderer-backgrounding --disable-backgrounding-occluded-windows`。用环境变量而不是 `ICoreWebView2EnvironmentOptions`，因为后者的官方辅助实现依赖 WRL，MinGW 下没有。
2. **宿主**：`controller_->put_IsVisible(TRUE)` 照常调用，让 WebView 自认为可见。
3. **页面**：把「等一帧」改成与 100 ms 定时器竞速的 `nextFrame()`，rAF 不来也能继续。这对界面模式没有可见影响。

由于浏览器参数不同，CLI 必须使用独立的用户数据目录 `%LOCALAPPDATA%\InkstonePdf\WebView2-Cli`（F11）。否则界面开着时跑 CLI，环境创建会因选项不一致而失败。多个 CLI 进程并发时参数相同，可以共用这个目录。

这三层是否足够，要在阶段 0 用真实构建验证，不能靠推断。

### 4.4 宿主与页面之间的协议扩充

沿用现有风格：宿主 → 页面是打包字符串，页面 → 宿主是扁平 JSON 对象。只新增，不改已有消息的字段。

宿主 → 页面，新增一条：

```text
cli-job|jobId|optionsB64|nameB64|markdownB64
```

- `jobId`：十进制整数，批量时递增，用于丢弃过期回应。
- `optionsB64`：`{"theme":"academic","accent":"#315b7d","paper":"a4","orientation":"portrait","margin":"normal"}` 的 UTF-8 Base64。强调色名字在宿主侧就换成十六进制值，页面只认 `#rrggbb`。

页面 → 宿主：

| 消息 | 变化 |
| --- | --- |
| `ready` | 不变。宿主在 CLI 模式下回 `host-ready|cli`，页面据此跳过欢迎稿渲染（F10） |
| `export-pdf` | 增加 `jobId`、`failedFormulas`、`failedDiagrams`。界面模式下宿主忽略这些字段 |
| `export-failed`（新增） | `{type, jobId, messageBase64}`。渲染管线抛异常时发出（F9）。界面模式下宿主忽略 |

`host-ready` 目前在 `parsePackedHostMessage` 里不检查后续字段，加 `|cli` 向后兼容；解析结果增加 `cli: true`。

页面侧处理 `cli-job` 的步骤（新增 `runCliJob`，放在 `web/js/host.js`）：

1. 把 `options` 写进四个 `<select>`，调用 `syncPaperSettings()`；强调色直接 `elements.paper.style.setProperty("--doc-accent", value)`。
2. `state.assetsMapped = true`，`updateDocumentName(name)`，`elements.editor.value = markdown`。
3. 记下 `state.cliJobId`，调用 `requestRender(true)`。后续与界面点「导出 PDF」是同一段代码。

非法的 `options` 取值（不在 `<option>` 列表里）由宿主在参数解析阶段就拒绝，页面不再二次校验。

### 4.5 宿主侧导出流程拆分

把 `ExportPdf` 拆成两段，界面行为不变：

```text
ExportPdf(message)                      界面入口：弹保存对话框 → PrintPdfTo(...)
PrintPdfTo(outputPath, settings, done)  公共部分：建打印设置 → PrintToPdf → 回调
```

CLI 收到 `export-pdf` 时直接走 `PrintPdfTo`，路径来自当前任务。

写文件方式：先打印到同目录的 `<名称>.pdf.inkstone-tmp`，成功后 `MoveFileExW(MOVEFILE_REPLACE_EXISTING)` 换成正式文件。目标被 PDF 阅读器占用时能得到明确的「输出被占用」错误（退出码 4），也不会留下半截文件。失败与超时路径都要删除临时文件。

### 4.6 CLI 运行状态机

在 `NativeApplication` 里加一个运行模式与任务队列：

```text
启动 → 解析参数 ──错误──► 写 stderr，退出 2（不创建窗口，不碰 WebView2）
           │
           ▼
   预检全部输入/输出路径（不存在的直接记为失败，不进队列）
           │
           ▼
   创建隐藏窗口 + WebView ──失败──► 退出 5
           │  页面 ready
           ▼
   取队首任务 ──► 读文件、SetAssetMapping、发 cli-job、启动看门狗定时器
           │                                   │
           │                     超时 ─────────┤► 记失败(6)，Stop() 并重新导航页面，取下一个
           ▼                                   │
   收到 export-pdf(jobId 匹配) → PrintPdfTo → 记结果
   收到 export-failed(jobId 匹配) → 记失败(1)
           │
           ▼
   队列空 → 输出汇总 → PostQuitMessage(退出码)
```

要点：

- 看门狗用 `SetTimer` 挂在隐藏窗口上，每个任务开始时重置。另设 30 秒的启动超时，覆盖「页面始终不发 `ready`」的情况。
- `jobId` 不匹配的回应一律丢弃，防止超时后的迟到消息污染下一个任务。
- 超时后页面状态不可信，重新 `NavigateToString` 一次再继续，而不是重建整个环境。
- CLI 模式下 `ShowStartupError` 与 `PostError` 改为：记录当前任务失败或以退出码 5 结束。CLI 路径上不允许出现任何 `MessageBoxW`、`GetOpenFileNameW`、`GetSaveFileNameW`、`ShellExecuteW`。
- CLI 模式下 `select-file`、`open-dropped-file`、`reveal-export`、`set-document-name` 四种页面消息直接忽略。

### 4.7 代码组织

`main.cpp` 已有 2418 行。新增逻辑里与 Win32 界面无关的部分放进独立文件，既控制主文件膨胀，也便于单元测试；`NativeApplication` 本身不拆。

| 文件 | 内容 | 依赖 |
| --- | --- | --- |
| `native/cli_options.h` / `.cpp`（新） | `CliOptions`、`CliJob` 结构；`ParseCommandLine(argv) → 结果或错误文本`；强调色名字表；帮助与版本文本；通配符展开；输出路径推导 | 仅标准库与 `<windows.h>` 的文件查找 |
| `native/console_io.h` / `.cpp`（新） | 连接控制台、区分控制台与管道、宽字符与 UTF-8 输出、JSON 字符串转义 | `<windows.h>` |
| `native/main.cpp`（改） | `wWinMain` 分流；`NativeApplication` 增加 CLI 模式、任务队列、看门狗；`ExportPdf` 拆分 | 以上两个头文件 |
| `native/version.h`（新） | `INKSTONE_VERSION` 字符串，供 `--version` 使用 | 无 |
| `web/js/host-protocol.js`（改） | 解析 `cli-job`、`host-ready|cli` | 无 |
| `web/js/host.js`（改） | `runCliJob` | |
| `web/js/render.js`（改） | `nextFrame()`；`export-pdf` 增字段；`catch` 里发 `export-failed`；CLI 模式不弹提示条 | |
| `web/js/app.js`（改） | CLI 模式下 `boot()` 不渲染欢迎稿 | |
| `build-native.ps1`（改） | 编译列表加入两个新的 `.cpp` | |

`web/build-ui.mjs` 的拼接顺序不变，不新增 JS 文件，所以 `web/build-ui.ps1` 的兜底实现也不用同步修改。

---

## 5. 实施阶段

每个阶段结束时工程都能构建，界面模式行为不变。

### 阶段 0：技术验证（约 0.5 天）

目的：在写正式代码前确认第 4.2、4.3 节成立。用一个临时分支，硬编码路径即可，产物不合入。

1. 在 `CreateMainWindow` 里去掉 `ShowWindow`，页面 `ready` 后自动打开 `tests/fixtures/regression.md` 并触发导出到固定路径。
2. 不加任何缓解措施跑一次，确认是否卡在 rAF（建立基线）。
3. 依次加上第 4.3 节的三层措施，记录每一层的效果。
4. 对比隐藏窗口导出的 PDF 与界面导出的 PDF：页数一致，Mermaid 图有内容，公式字体正确，本地图片存在。
5. 界面开着的同时跑一次，确认独立用户数据目录确实避免了环境创建失败。

通过标准：`regression.md` 在隐藏窗口下 10 秒内导出，内容与界面导出一致。

不通过时的退路，按顺序尝试：`HWND_MESSAGE` 父窗口；把窗口放到屏幕外并以 `SW_SHOWNOACTIVATE` 显示，加 `WS_EX_TOOLWINDOW` 避免出现在任务栏。最后一条一定可行，但会有一个屏幕外的真实窗口。

### 阶段 1：参数解析与控制台（CLI-01、CLI-05 的一半，约 1 天）

1. 新增 `native/version.h`、`native/cli_options.*`、`native/console_io.*`。
2. `wWinMain` 开头取 `argv` 并分流：
   - 无参数 → 现有流程。
   - `--help` / `--version` → 输出后返回 0，不初始化 OLE，不创建窗口。
   - 解析失败 → stderr，返回 2。
3. `build-native.ps1` 加入新源文件。
4. 新增 `tests/native/cli_options_test.cpp` 与 `tests/run-native-tests.ps1`（用 `-mconsole` 单独编译成测试程序并运行）。

验收：

```powershell
.\build.ps1
$p = Start-Process .\native\build\InkstonePdf.exe -ArgumentList '--version' -Wait -PassThru -RedirectStandardOutput out.txt
$p.ExitCode        # 0
Get-Content out.txt # 墨印 InkstonePdf <版本>
```

双击 EXE 仍直接打开界面，没有控制台闪现。

### 阶段 2：带路径启动界面（CLI-02，约 0.5 天）

1. 唯一的位置参数是存在的 Markdown 文件时，把绝对路径写入 `pendingOpenPath_`，其余走现有流程。
2. 文件不存在或扩展名不支持时仍打开界面，`ready` 后用现有的 `PostError` 提示，不要静默失败。

验收：把 `.md` 拖到 `InkstonePdf.exe` 图标上，界面打开并载入该文稿，同目录的相对路径图片能显示。

这一阶段独立于无界面转换，改动只有十几行，可以先单独合入。

### 阶段 3：单文件无界面转换（CLI-03、CLI-04、CLI-07，约 2 至 3 天）

宿主：

1. `NativeApplication` 增加 `mode_`（界面 / CLI）、任务队列、结果列表。
2. `CreateMainWindow` 按模式分支：CLI 不显示窗口、不注册拖放。
3. `InitializeWebView` 按模式选择用户数据目录并设置浏览器参数环境变量。
4. 拆分 `ExportPdf` → `PrintPdfTo`，加入临时文件加改名。
5. `OnWebMessage` 增加 CLI 分支：`ready` → 发 `host-ready|cli` 并启动第一个任务；`export-pdf` / `export-failed` 按 `jobId` 处理。
6. 错误出口改道（第 4.6 节）。
7. 看门狗定时器与启动超时。

页面：

8. `host-protocol.js` 解析 `cli-job` 与 `host-ready|cli`。
9. `host.js` 增加 `runCliJob`。
10. `render.js`：`nextFrame()`、扩充 `export-pdf` 字段、`catch` 分支回传 `export-failed`。
11. `app.js`：CLI 模式跳过欢迎稿渲染。

验收：

```powershell
$exe = '.\native\build\InkstonePdf.exe'
$p = Start-Process $exe -ArgumentList 'convert','tests\fixtures\regression.md','-o','out\r.pdf','--theme','academic','--landscape' -Wait -PassThru
$p.ExitCode   # 0；out\r.pdf 以 %PDF- 开头，横向，学术样式
```

并逐项确认：输入不存在 → 3；输出文件被阅读器打开 → 4，原文件未损坏；`--timeout 1` 配大文稿 → 6，无残留临时文件；界面开着时跑 CLI → 成功；全程无任何窗口或对话框出现。

### 阶段 4：批量、JSON 与严格模式（CLI-06、CLI-05 剩余，约 1 至 1.5 天）

1. 多输入、通配符展开、`--out-dir`、同名输出冲突检测（两个输入推导出同一输出路径时按用法错误处理，退出码 2）。
2. 队列逐个执行，复用同一个 WebView。启动成本只付一次。
3. 人读汇总与 `--json` 输出。
4. `--strict`、`--no-overwrite`、`--quiet`。

验收：三个文件（其中一个不存在）批量转换，两个成功、一个失败，退出码 3，`--json` 输出能被 `ConvertFrom-Json` 解析。

### 阶段 5：测试、文档与发布（CLI-08，约 1 天）

1. 补全第 6 节的测试。
2. README 增加「命令行用法」一节：调用形式、选项表、退出码表、第 4.1 节的各环境行为表、三个示例（PowerShell、批处理、Python）。
3. CHANGELOG 增加 CLI-01 至 CLI-08 条目。
4. `PIPELINE-MAP.md` 的消息表补上 `cli-job`、`export-failed` 与 `export-pdf` 的新字段。
5. `.\publish.ps1`，确认仍是单个 EXE，记录体积变化（预期增加不到 100 KiB）。

合计约 6 至 8 个工作日。

---

## 6. 测试计划

### 6.1 自动化

| 层 | 文件 | 覆盖 | 运行方式 |
| --- | --- | --- | --- |
| 参数解析（C++） | `tests/native/cli_options_test.cpp` | 每个选项的合法与非法取值；`--key=value`；`--` 终止符；未知选项；缺值；`-o` 与多输入冲突；输出路径推导；强调色名字与十六进制；通配符展开 | `tests/run-native-tests.ps1` |
| 协议（JS） | `tests/host-protocol.test.mjs`（扩充） | `cli-job` 正常解析；字段缺失返回 `invalid`；`options` 不是合法 JSON 返回 `invalid`；`host-ready|cli`；原有消息结果不变 | `node --test` |
| 端到端 | `tests/cli-smoke.ps1`（新） | 见下表 | 需要 Windows 与 WebView2 Runtime |

端到端用例（全部用 `Start-Process -Wait -PassThru` 加输出重定向）：

| 用例 | 期望 |
| --- | --- |
| `--version`、`--help` | 退出码 0，stdout 非空 |
| 未知选项 | 2，stderr 含选项名 |
| `convert regression.md -o x.pdf` | 0；文件以 `%PDF-` 开头；大于 20 KB |
| 同上加 `--json` | stdout 是合法 JSON，`ok` 为 true，`failedImages` 为 0 |
| 输入不存在 | 3 |
| 输出目录不存在 | 0，目录被创建 |
| `--no-overwrite` 且目标已存在 | 4，原文件修改时间未变 |
| 含一张不存在图片的文稿 | 默认 0 且 `status` 为 `partial`；加 `--strict` 为 7 |
| 中文文件名与带空格路径 | 0 |
| 两个输入加 `--out-dir` | 0，生成两个 PDF |
| 连续运行两次 | 都为 0（验证用户数据目录可复用） |

### 6.2 手工回归

- 界面模式完整走一遍 `PIPELINE-MAP.md` 第 6 节的清单，确认拆分 `ExportPdf` 和修改 `nextFrame()` 没有带来回归。
- 同一份 `regression.md`，界面导出与 CLI 导出的 PDF 逐页目视对比：六种主题各一次，A4 与 Letter、横向与纵向各一次。
- 双击启动无控制台闪现；从 cmd、PowerShell、批处理、Python 各调用一次，核对第 4.1 节表格里的行为。
- 卸载或屏蔽 WebView2 Runtime 的机器上运行 CLI：退出码 5，stderr 有安装提示，无消息框。

---

## 7. 风险与应对

| 风险 | 可能性 | 影响 | 应对 |
| --- | --- | --- | --- |
| 隐藏窗口下 rAF、定时器被节流，导出挂起 | 高 | 功能不可用 | 第 4.3 节三层措施；阶段 0 先验证；看门狗保证最坏情况是超时退出而不是挂死 |
| 隐藏窗口下 Mermaid 布局测量得到零尺寸 | 中 | 图表空白 | 固定 1280×900 视口；阶段 0 对比 PDF；退路是屏幕外真实窗口 |
| 终端里手敲时不等待、输出错位 | 确定发生 | 体验问题，不影响脚本 | README 写明各环境的调用方式；保留第 9 节的启动器方案 |
| 界面与 CLI 同时运行导致环境创建失败 | 中 | CLI 报错退出 | 独立用户数据目录；端到端测试覆盖 |
| 修改 `render.js` 影响界面导出 | 低 | 回归 | 改动限于「等一帧」的实现与新增消息字段；手工回归清单 |
| CI 等无人值守场景处理不可信 Markdown | 视使用方式 | 文稿可用绝对路径把本机任意图片嵌进 PDF，网络图片会发起外联 | 这是现有行为（`SEC-01` 未实施），CLI 不放大也不修复；在 README 的命令行一节写明。如需要可在后续增加 `--no-remote-images` 与限制图片根目录的选项 |
| 临时文件残留 | 低 | 磁盘垃圾 | 失败与超时路径都删除；进程被强杀时无法保证，文件名带固定后缀便于清理 |
| 超长路径（超过 260 字符） | 低 | 打开或写入失败 | 本次不专门处理，按普通 IO 失败报告（退出码 3 或 4） |

---

## 8. 向后兼容

- 无参数启动的行为、界面、导出对话框完全不变。
- 页面 → 宿主的 `export-pdf` 只增字段；宿主 → 页面的已有消息格式不变；`tests/host-protocol.test.mjs` 现有用例应全部原样通过。
- 发布物仍是单个 `InkstonePdf.exe`，运行时依赖不变。
- 新增一个用户数据目录 `%LOCALAPPDATA%\InkstonePdf\WebView2-Cli`，仅在首次运行 CLI 时创建。

---

## 9. 后续可选（不在本次范围）

| 项 | 说明 |
| --- | --- |
| 控制台启动器 | 一个 `-mconsole` 的小程序 `inkstone.exe`，`CreateProcessW` 调主程序并继承标准句柄、等待、透传退出码。解决手敲时不等待的问题。主程序不需要改动 |
| 标准输入 | `convert - -o out.pdf --base-dir <目录>`，从 stdin 读 Markdown |
| `--watch` | 监听输入文件变化自动重转 |
| 右键菜单与文件关联 | 「用墨印转成 PDF」，基于 CLI-02 与 CLI-03 注册 shell verb |
| 安全选项 | `--no-remote-images`、`--asset-root <目录>`，与 `SEC-01` 一并设计 |
| 配置文件 | `--config inkstone.json`，与 `UX-03`（排版偏好持久化）共用格式 |

---

## 10. 开工前需要你确认的事项

1. **基线提交。** 工作区有 7 个已修改文件和大量未跟踪文件（含 `web/js/`、`tests/`、KaTeX 与 Mermaid 资源）都没有提交。建议先把当前状态提交为基线，再开 CLI 分支，否则 CLI 的改动会和之前的优化项混在同一个差异里。
2. **`src/` 目录。** 它是根目录的一份未跟踪副本，抽查的源文件完全相同，只有 `build-native.ps1` 的提示文案不同（一份中文一份英文）。本计划以根目录为准、不动 `src/`。如果 `src/` 才是你日常修改的位置，请告知。
3. **控制台方案。** 第 4.1 节推荐方案 A（单 EXE）。如果你更看重在终端里手敲的体验，可以把第 9 节的启动器提前到本次范围，工作量约加 0.5 天，发布物变成两个文件。
4. **版本号。** 目前代码里没有产品版本号，`--version` 需要一个。建议从 `1.1.0` 起，并同时写进 `resources.rc` 的版本信息资源。
5. **覆盖策略。** 计划默认覆盖已有输出（与多数命令行工具一致），用 `--no-overwrite` 关闭。如果你希望默认不覆盖，改一个默认值即可。
