# 墨印（Inkstone PDF）

一款面向 Windows 的轻量 Markdown 转 PDF 桌面工具。程序使用原生 Win32/C++ 作为桌面宿主、HTML/CSS/JavaScript 作为界面，并通过系统 WebView2 完成预览与 PDF 导出。

当前原生 Release 单文件约 5.7 MiB。目标电脑无需安装 .NET Desktop Runtime。

## 已实现功能

- 选择或拖入 `.md`、`.markdown`、`.txt` 文件；两种方式都会关联文稿所在目录，从而加载相对路径图片
- 在应用内编辑 Markdown 并实时预览
- 支持标题、列表、引用、表格、代码块、Mermaid 图表、LaTeX 数学公式和图片
- 支持相对路径、绝对路径和 `file://` 本地图片
- 支持 HTTP(S) 网络图片
- 提供典雅书卷、现代简洁、学术论文、商务报告、杂志专栏、技术手册六种文档样式
- 提供朱砂、松石、靛青、紫檀、琥珀五种 PDF 强调色
- 支持 A4 / Letter、横向 / 纵向、三档页边距
- 一键导出 PDF，文稿内容始终在本机处理
- 支持命令行无界面转换：`InkstonePdf.exe convert 笔记.md -o 笔记.pdf`，供终端、批处理、CI 和其他程序调用

## 命令行用法

`InkstonePdf.exe` 可以不打开界面、不弹对话框地把 Markdown 转成 PDF。转换结果与在界面里点「导出 PDF」走同一条渲染管线（Marked → DOMPurify → Mermaid → KaTeX → `PrintToPdf`），逐像素同源。

### 调用形式

```text
InkstonePdf.exe                          打开界面（原有行为）
InkstonePdf.exe <文件.md>                打开界面并载入该文稿
InkstonePdf.exe convert <输入...> [选项]  无界面转换
InkstonePdf.exe --help | -h | /?         打印帮助
InkstonePdf.exe --version | -V           打印版本
```

`convert` 支持多输入与文件名通配符（`*` 与 `?`，不递归）；输入支持 `.md`、`.markdown`、`.txt`。`--` 之后的参数全部视为输入路径，用于以 `-` 开头的文件名。

### convert 选项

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

支持 `--key value` 与 `--key=value` 两种写法。未知选项、缺少取值、非法取值一律以退出码 2 结束，并在 stderr 给出一行原因。

默认输出（人读，逐文件一行写 stdout）：

```text
[1/2] 笔记.md → D:\文档\笔记.pdf  (184 KB, 1.3s)
[2/2] 报告.md → D:\文档\报告.pdf  (2 张图片未加载)
完成：2 成功，0 失败
```

`--json` 输出一行 UTF-8（成功条目带渲染统计，失败条目带退出码与原因）：

```json
{"ok":true,"results":[{"input":"D:\\文档\\笔记.md","output":"D:\\文档\\笔记.pdf","status":"success","failedImages":0,"failedFormulas":0,"failedDiagrams":0,"bytes":188416,"elapsedMs":1310}]}
```

`status` 取值：`success`、`partial`（写出了 PDF 但有内容未渲染）、`failed`。

### 退出码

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

批量时全部成功为 0；否则取第一个失败文件的码，其余文件照常继续处理。

### 各调用环境的行为

程序是单一 GUI 子系统的 EXE，发布包里仍然只有一个文件。在终端里手敲时提示符会先返回、不等待进程结束；被脚本或其他程序以子进程调用时行为完全正常。

| 环境 | 是否等待结束 | 能否拿到退出码 |
| --- | --- | --- |
| `.bat` / `.cmd` 脚本内 | 是 | 是，`%ERRORLEVEL%` |
| cmd 手敲 | 否，需 `start /wait InkstonePdf.exe convert ...` | 加 `start /wait` 后可以 |
| PowerShell 手敲 | 否，需 `Start-Process -Wait -PassThru`，或接管道 `... \| Out-Host` | 是，`$LASTEXITCODE` 或 `.ExitCode` |
| Python `subprocess`、Node `child_process`、CI 步骤 | 是 | 是 |

### 示例

PowerShell：

```powershell
$p = Start-Process .\InkstonePdf.exe -ArgumentList @(
    'convert', 'D:\文档\笔记.md',
    '-o', 'D:\输出\笔记.pdf',
    '--theme', 'academic', '--landscape'
) -Wait -PassThru
$p.ExitCode   # 0
```

批处理：

```bat
InkstonePdf.exe convert "D:\文档\笔记.md" -o "D:\输出\笔记.pdf" --theme academic
if errorlevel 1 exit /b %errorlevel%
```

Python：

```python
import subprocess

result = subprocess.run(
    ["InkstonePdf.exe", "convert", "笔记.md", "-o", "笔记.pdf", "--json"],
    capture_output=True,
    text=True,
    check=False,
)
print(result.returncode)
print(result.stdout)
```

### 无人值守场景的安全提醒

`convert` 按文稿里的绝对路径把本机任意图片嵌进 PDF，网络图片会从原地址发起请求。处理不可信来源的 Markdown 时请注意这一点：文稿可以用 `![x](C:\secret.png)` 读取运行账户可访问的任意图片。这是界面导出一直以来的行为（见「当前边界」），命令行并未放大或修复它。

## 使用环境

- Windows 10 或 Windows 11（x64）
- Microsoft Edge WebView2 Runtime（Windows 10/11 通常已安装）

发布包只有一个 `InkstonePdf.exe`。程序不依赖 .NET Desktop Runtime；如果极少数精简版 Windows 没有 WebView2 Runtime，需要先安装 Microsoft Edge WebView2 Runtime。

## 开发环境

- .NET 8 SDK，仅用于从 NuGet 还原锁定版本的 WebView2 C/C++ SDK
- MinGW-w64 x64，并确保 `g++.exe` 和 `windres.exe` 已加入 `PATH`
- Node.js，用于在编译前把 `web/styles` 与 `web/js` 拼成单一页面（`build-native.ps1` 会调用；若没有 Node，则使用 `web/build-ui.ps1` 里的 PowerShell 兜底）

运行开发构建：

```powershell
.\build.ps1
```

生成 Release 单文件：

```powershell
.\publish.ps1
```

输出位置：

```text
dist\InkstonePdf.exe
```

也可以直接调用底层构建脚本并指定配置或输出目录：

```powershell
.\build-native.ps1 -Configuration Release -OutputDirectory .\dist
```

运行仓库自带的自动化检查（Node.js 内置测试运行器，无需安装依赖）。数学扩展、宿主协议和净化配置直接 import `web/js/`：

```powershell
node --test tests/math-extension.test.mjs tests/host-protocol.test.mjs tests/sanitize.test.mjs
```

原生单元测试（参数解析，`-mconsole` 单独编译成测试程序）与命令行端到端冒烟测试：

```powershell
.\tests\run-native-tests.ps1
.\tests\cli-smoke.ps1
```

更新内置 KaTeX（仅在升级版本时需要，日常构建不依赖）：

```powershell
npm pack katex@0.16.45
tar -xzf katex-0.16.45.tgz
.\vendor-katex.ps1 -KatexDistDirectory .\package\dist
```

## 架构

```text
Win32 原生窗口
  └─ WebView2
      ├─ 内嵌 HTML/CSS 界面
      ├─ Marked：Markdown 解析
      ├─ DOMPurify：HTML 清理
      ├─ Mermaid：图表渲染
      ├─ KaTeX：数学公式渲染（字体已内联进界面资源）
      └─ WebView2 PrintToPdf：PDF 导出
```

本地图片不会经由网络上传。选择 Markdown 文件后，网页层把本地图片地址转换为应用内部地址，原生宿主只读取受支持的图片格式并直接返回给 WebView2；预览和 PDF 打印因此使用同一份已加载图片。

## 项目结构

```text
native/main.cpp                    Win32/WebView2 原生宿主（含文件拖放、PDF 导出与 CLI 模式）
native/cli_options.h/.cpp          命令行解析、通配符展开、输出路径推导（可独立测试）
native/console_io.h/.cpp           控制台连接、控制台/管道输出分流、JSON 转义
native/version.h                   产品版本号
native/resources.rc                EXE 内嵌资源；IDR_WEB_UI 指向拼接后的页面
native/generated/web-ui.html       构建时生成的单一界面（不提交）
native/WebView2Dependencies.csproj WebView2 SDK 依赖清单
native/packages.lock.json          锁定的 NuGet 依赖
native/vendor/                     Marked、DOMPurify、Mermaid、KaTeX 与第三方许可
web/index.html                     界面骨架（含 KaTeX 占位符与拼接标记）
web/styles/app.css                 界面样式
web/js/math-extensions.js          数学分词扩展（测试直接 import）
web/js/host-protocol.js            打包字符串协议（权威格式；测试直接 import）
web/js/sanitize.js                 DOMPurify 配置与预览/SVG 二次剥离
web/js/render.js                   预览调度、Mermaid/KaTeX、导出前等待
web/js/host.js                     宿主消息的唯一应用路径
web/js/app.js                      界面状态、欢迎稿与交互
web/build-ui.mjs                   把样式和脚本拼成单一页面
web/build-ui.ps1                   构建入口：优先调用上面的 Node 脚本
build-native.ps1                   原生编译脚本（先拼接界面，再 windres / g++）
build.ps1                          开发构建入口
publish.ps1                        Release 发布入口，仍产出单个 EXE
vendor-katex.ps1                   重新生成内置 KaTeX 资源（含字体 base64 内联）
tests/                             数学分词、宿主协议与净化夹具
tests/native/cli_options_test.cpp  参数解析单元测试
tests/run-native-tests.ps1         编译并运行原生单元测试
tests/cli-smoke.ps1                命令行端到端冒烟测试
```

## 本地图片写法

下面几种写法都受支持：

```markdown
![同目录图片](cover.png)
![子目录图片](images/chart.png)
![上级目录图片](../assets/logo.png)
![绝对路径图片](D:\Pictures\photo.jpg)
```

## 数学公式写法

公式使用 KaTeX 在本地渲染（内置 0.16.45，字体已内联，无需联网）。支持以下定界符：

```markdown
行内公式 $E = mc^2$ 与 \( \alpha + \beta \)

$$
\int_{0}^{1} x^{2}\,\mathrm{d}x = \frac{1}{3}
$$

\[
\frac{\partial f}{\partial x} = 2x
\]
```

也可以用 ` ```math ` 围栏书写多行显示公式：

````markdown
```math
\begin{aligned}
  f(x) &= (x + 1)^2 \\
       &= x^2 + 2x + 1
\end{aligned}
```
````

支持的数学子集由 KaTeX 决定。`equation`、`align`、`aligned`、`array`、`cases`、`matrix` 系列等环境以及 `\tag` 手动编号均可使用；以下写法不被支持：`\label` 与 `\ref` 交叉引用（会保留源码并给出提示）、`\href` 与 `\includegraphics` 等需要信任的命令（出于安全考虑未启用 `trust`，会以红色错误样式显示命令名）、跨公式共享的自定义宏与 `\usepackage` 这类文档级指令，以及 mhchem 等 KaTeX 可选扩展。

行内公式允许以数字开头（`$0$`、`$2\times2$`、`$120^\circ$`）；`\text{...}` 里嵌套的 `$...$` 不会被误判为公式结束（与 KaTeX 官方 auto-render 的括号感知规则一致）。作为代价，`$100 与 $200` 这类货币写法会保持原文——这是用于区分公式与货币文本的启发式规则。

Mermaid 图表节点标签内的公式目前不会渲染，标签会保持原文（内置 Mermaid 的公式渲染依赖 HTML 标签模式，而应用出于安全考虑使用纯 SVG 标签模式）。

## 当前边界

- 为避免 Markdown 中的原始 HTML 注入应用界面，原始 HTML 标签默认不会渲染。欢迎页和侧栏「限制说明」里写了同一条边界。
- 从资源管理器拖入文件时，宿主优先用窗口拖放（`IDropTarget` / `WM_DROPFILES`）拿到完整路径；若 WebView 子窗口一时无法接管，页面会把拖入的 `File` 交给 WebView2 的 `ICoreWebView2File`（运行时 1.0.1774.30 起提供 `get_Path`）。两条路径都与「选择文件」一样读取文稿并设置图片目录。只有运行时没有给出路径时，才会退回纯文本载入，并提示改用「选择文件」。
- `$100 与 $200` 这类货币写法会保持原文。Mermaid 节点标签里的公式不会排版。
- 本地图片支持 PNG、JPEG、GIF、WebP、BMP、SVG、ICO 和 AVIF，单张最大 100 MiB。
- 网络图片由 WebView2 从原地址加载；超时或格式无法识别时，导出后会给出失败数量提示。
- Mermaid 围栏会在本地渲染为静态 SVG；图表中的点击事件和 HTML 标签不会启用。
- 公式渲染失败时会保留原始源码并提示失败数量；过宽的显示公式会自动缩小以适应页面宽度。
- 代码语法高亮尚未加入。
