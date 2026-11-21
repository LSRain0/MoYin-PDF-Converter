# 墨印 Mermaid `flowchart LR` 显示可行性方案

## 1. 结论摘要

在墨印当前的 Win32 + WebView2 架构中支持 Mermaid 具有较高可行性。推荐方案是在单文件 EXE 中内嵌固定版本的 Mermaid 浏览器运行时，将 Markdown 中的 ````mermaid` 围栏在预览阶段异步转换成 SVG，并等待图表和字体排版完成后再调用 WebView2 的 `PrintToPdf`。

该方案不需要服务器、Node.js、Chromium 或 CDN，能够保持“文稿在本机处理”和单文件发布的产品边界。主要代价是可执行文件体积增加，以及 Markdown 渲染流程由同步变为异步。

本次实现采用完整的 `mermaid@11.16.1` 自包含浏览器包。该文件原始大小为 3,566,058 字节。Release EXE 从原有的 1,675,776 字节增长到 5,314,560 字节，实际增加 3,638,784 字节（约 3.47 MiB）。

## 2. 问题定位

实验报告中的源码为标准 Mermaid 围栏：

````text
```mermaid
flowchart LR
    User["用户浏览器"] --> Frontend["React / Vite 前端"]
    ...
```
````

`flowchart LR` 表示从左向右布局，中文文字用双引号包裹也符合 Mermaid 官方语法。因此，截图中显示为深色代码块不是图表本身的语法错误。

当前墨印的渲染链路如下：

1. Marked 把围栏转换为 `<pre><code class="language-mermaid">...</code></pre>`。
2. DOMPurify 清理 Marked 生成的 HTML。
3. 网页层把 HTML 直接写入预览区域。
4. 导出时只等待图片、字体和两个动画帧，然后通知原生宿主打印 PDF。

这条链路中没有 Mermaid 解析或 SVG 生成阶段，因此所有 `mermaid` 围栏都会按普通代码块显示。

## 3. 方案比较

| 方案 | 离线 | 单文件 | 通用图表 | 主要代价 | 结论 |
| --- | --- | --- | --- | --- | --- |
| 内嵌完整 Mermaid | 是 | 是 | 最完整 | EXE 增大约一个运行时资源 | 推荐 |
| 内嵌 Mermaid Tiny | 是 | 是 | 缺少 Mindmap、Architecture、KaTeX 等 | 兼容范围变窄 | 体积优化备选 |
| Mermaid CLI 预渲染 | 是 | 否 | 完整 | 依赖 Node.js 和 Chromium | 不适合桌面单文件 |
| CDN 动态加载 | 否 | 表面上是 | 完整 | 网络、隐私和可用性风险 | 排除 |
| 把当前图转成 PNG/SVG | 是 | 是 | 仅当前图 | 不能复用，编辑后需重新生成 | 仅应急 |

完整 Mermaid 的自包含脚本可以直接沿用现有的原生资源注入机制。ESM 分块版本虽然入口较小，但运行时还需要加载多个相对路径模块；墨印使用 `NavigateToString` 打开内嵌页面，没有天然的模块文件地址，因此需要额外设计虚拟资源域和模块分发，复杂度高于自包含脚本。

## 4. 推荐实现

### 4.1 依赖与原生资源

- 固定使用 `mermaid@11.16.1`，保存自包含的 `mermaid.min.js` 和 MIT 许可证。
- 在资源表中增加 Mermaid 脚本，并在 Marked、DOMPurify 之后通过 `AddScriptToExecuteOnDocumentCreated` 注册。
- 不改变 WebView2 的 Markdown 加载和 PDF 导出消息协议。

### 4.2 Markdown 与图表渲染

1. 继续使用 Marked 解析 Markdown，并先用现有 HTML 配置执行 DOMPurify。
2. 在清理后的临时 DOM 中查找 `pre > code.language-mermaid`。
3. 从 `textContent` 读取图表源码，避免把源码当作 HTML 执行。
4. 逐张调用 `await mermaid.render(uniqueId, source)`，避免多个图表共享状态或 ID。
5. 使用 DOMPurify 的 SVG 配置再次清理 Mermaid 返回结果。
6. 用 `.mermaid-diagram` 容器替换原代码块；普通语言代码块保持原样。

Mermaid 初始化采用以下安全边界：

- `startOnLoad: false`：只渲染当前预览中的目标节点。
- `securityLevel: "strict"`：禁用图表点击行为并转义标签中的 HTML。
- `htmlLabels: false`：优先使用 SVG 文字，降低 `foreignObject` 带来的清理和打印差异。
- 锁定主题、主题 CSS、字体、最大文字量和最大边数等安全配置，阻止文稿内指令放宽站点级限制。
- 不调用 Mermaid 返回的交互绑定函数；PDF 图表只需要静态 SVG。

### 4.3 异步与竞态

Mermaid 渲染是异步操作，预览流程必须携带现有的请求编号：

- 新编辑触发新的请求后，旧请求生成的 SVG 不得写回预览。
- 多张图按文档顺序渲染，任何单图失败都不能阻止其他正文和图表。
- 导出请求必须等待全部图表处理完毕，再等待图片、`document.fonts.ready` 和两个动画帧。

### 4.4 错误回退

语法错误、空图或安全清理失败时：

- 在该图位置显示明确的“Mermaid 图表渲染失败”提示；
- 保留原始代码块，便于用户修改；
- 其他正文和图表继续显示；
- PDF 仍允许导出，并将错误提示与源码一同保留，避免静默丢失内容。

### 4.5 打印布局

- SVG 宽度限制为正文宽度，高度按比例调整。
- 图表容器禁止内部分页，防止节点或连线被分页切开。
- `flowchart LR` 过宽时整体缩放，不出现横向滚动条或裁切。
- 预览与 PDF 使用同一 DOM，避免两套渲染结果不一致。

## 5. 验证矩阵

### 5.1 功能

- 当前 Mind Palace 完整架构图：中文、引号、点号路径、多分支和 `LR` 布局。
- 最小图：`flowchart LR; A --> B`。
- 同一文档中的多张 Mermaid 图。
- Mermaid 图与普通 JavaScript/Python 代码块混排。
- 空图、未知图表类型和明显语法错误。

### 5.2 排版

- A4 与 Letter。
- 纵向与横向。
- 六种文档主题和五种强调色。
- 图表不得继承深色代码块背景，不得超出正文宽度。

### 5.3 时序与可靠性

- 快速连续编辑时，旧图不得覆盖新图。
- 修改图表后立即导出，PDF 必须包含最新版本。
- 断网启动、预览和导出均能完成，Mermaid 不访问 CDN。
- 单张图失败时，其他图和正文仍正常。

### 5.4 PDF 验收

- 对导出的 PDF 进行页面渲染检查，而不是只检查文件是否存在。
- 节点、箭头、连线和中文标签完整可见。
- SVG 不被拆页或裁切，普通代码块行为不回归。
- Release 构建无编译警告和错误，并记录构建前后的 EXE 大小与 SHA-256。

## 6. 风险与回滚

| 风险 | 控制措施 |
| --- | --- |
| EXE 体积明显增长 | 记录实际增量；如未来必须压缩，再单独评估 Mermaid Tiny |
| 恶意图表配置 | strict 模式、锁定配置、SVG 二次清理、不绑定交互 |
| 异步结果覆盖 | 复用请求编号并丢弃过期渲染 |
| 宽图缩放后文字较小 | 保持完整不裁切；用户可选择横向纸张提高可读性 |
| 某种图表渲染失败 | 局部错误提示和源码回退，不影响整篇文档 |

回滚时只需移除 Mermaid 原生资源、网页层图表增强函数和对应样式；Marked、DOMPurify、图片映射与 PDF 打印流程可以恢复为原有同步链路。

## 7. 实施与验证记录

验证日期：2026-08-07。

- `publish.ps1` 成功生成 `dist/InkstonePdf.exe`，大小为 5,314,560 字节，SHA-256 为 `AAEE6360C2D6EC660BA1619DFBEBCA950533E6FBDF4C8B57D1202DFE75A6B372`。
- 构建没有错误；MinGW 仍报告 WebView2 生成头文件和既有函数指针转换的 3 条警告，本次 Mermaid 代码没有产生新的编译警告。
- 在 Release 桌面程序中载入 `Mind-Palace-项目实验报告3.md`，原深色代码块已替换为完整的左到右 SVG 架构图，中文节点、箭头和连线显示正常。
- 默认 A4 纵向导出得到 23 页 PDF。架构图完整排在第 6 页顶部，没有横向裁切或分页拆分；后续“功能模块设计”表格正常。
- 验证 PDF 大小为 2,089,521 字节，SHA-256 为 `90C39AFCE888F3E676AA88AF00BCA4A7FBE71F1DD8835ADF5C8808F825B83A0B`。
- 补充烟雾测试确认：普通 JavaScript 围栏仍显示为代码块；错误 Mermaid 图显示局部错误提示并保留源码，不影响同文档中的有效图表。

## 8. 参考资料

- [Mermaid Flowchart Syntax](https://mermaid.js.org/syntax/flowchart)
- [Mermaid Usage](https://mermaid.js.org/config/usage.html)
- [Mermaid Configuration and securityLevel](https://mermaid.js.org/config/schema-docs/config.html)
- [Mermaid RenderResult API](https://mermaid.js.org/config/setup/mermaid/interfaces/RenderResult.html)
