# 墨印（Inkstone PDF）

一款面向 Windows 的轻量 Markdown 转 PDF 桌面工具。程序使用原生 Win32/C++ 作为桌面宿主、HTML/CSS/JavaScript 作为界面，并通过系统 WebView2 完成预览与 PDF 导出。

当前原生 Release 单文件约 1.6 MiB。目标电脑无需安装 .NET Desktop Runtime。

## 已实现功能

- 选择或拖入 `.md`、`.markdown`、`.txt` 文件
- 在应用内编辑 Markdown 并实时预览
- 支持标题、列表、引用、表格、代码块和图片
- 支持相对路径、绝对路径和 `file://` 本地图片
- 支持 HTTP(S) 网络图片
- 提供典雅书卷、现代简洁、学术论文、商务报告、杂志专栏、技术手册六种文档样式
- 提供朱砂、松石、靛青、紫檀、琥珀五种 PDF 强调色
- 支持 A4 / Letter、横向 / 纵向、三档页边距
- 一键导出 PDF，文稿内容始终在本机处理

## 使用环境

- Windows 10 或 Windows 11（x64）
- Microsoft Edge WebView2 Runtime（Windows 10/11 通常已安装）

发布包只有一个 `InkstonePdf.exe`。程序不依赖 .NET Desktop Runtime；如果极少数精简版 Windows 没有 WebView2 Runtime，需要先安装 Microsoft Edge WebView2 Runtime。

## 开发环境

- .NET 8 SDK，仅用于从 NuGet 还原锁定版本的 WebView2 C/C++ SDK
- MinGW-w64 x64，并确保 `g++.exe` 和 `windres.exe` 已加入 `PATH`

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

## 架构

```text
Win32 原生窗口
  └─ WebView2
      ├─ 内嵌 HTML/CSS 界面
      ├─ Marked：Markdown 解析
      ├─ DOMPurify：HTML 清理
      └─ WebView2 PrintToPdf：PDF 导出
```

本地图片不会经由网络上传。选择 Markdown 文件后，网页层把本地图片地址转换为应用内部地址，原生宿主只读取受支持的图片格式并直接返回给 WebView2；预览和 PDF 打印因此使用同一份已加载图片。

## 项目结构

```text
native/main.cpp                    Win32/WebView2 原生宿主
native/resources.rc                EXE 内嵌资源
native/WebView2Dependencies.csproj WebView2 SDK 依赖清单
native/packages.lock.json          锁定的 NuGet 依赖
native/vendor/                     Marked、DOMPurify 与第三方许可
web/index.html                     内嵌的完整界面
build-native.ps1                   原生编译脚本
build.ps1                          开发构建入口
publish.ps1                        Release 发布入口
```

## 本地图片写法

下面几种写法都受支持：

```markdown
![同目录图片](cover.png)
![子目录图片](images/chart.png)
![上级目录图片](../assets/logo.png)
![绝对路径图片](D:\Pictures\photo.jpg)
```

## 当前边界

- 为避免 Markdown 中的原始 HTML 注入应用界面，原始 HTML 标签默认不会渲染。
- 拖入文件时，浏览器安全模型无法获得原文件目录，因此相对路径图片只在“点击选择文件”的方式下加载。
- 本地图片支持 PNG、JPEG、GIF、WebP、BMP、SVG、ICO 和 AVIF，单张最大 100 MiB。
- 网络图片由 WebView2 从原地址加载；超时或格式无法识别时，导出后会给出失败数量提示。
- Mermaid、LaTeX 数学公式和代码语法高亮尚未加入第一版。
