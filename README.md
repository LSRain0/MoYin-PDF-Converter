# 墨印（Inkstone PDF）

一款面向 Windows 的轻量 Markdown 转 PDF 桌面工具。程序使用 WPF 作为桌面外壳、HTML/CSS/JavaScript 作为界面，并通过系统 WebView2 完成 PDF 排版与导出。

## 已实现功能

- 选择或拖入 `.md`、`.markdown`、`.txt` 文件
- 在应用内编辑 Markdown 并实时预览
- 支持标题、列表、引用、表格、代码块和图片
- 自动嵌入 Markdown 文件旁的本地图片和 HTTP(S) 网络图片
- 提供典雅书卷、现代简洁、学术论文、商务报告、杂志专栏、技术手册六种文档样式
- 提供朱砂、松石、靛青、紫檀、琥珀五种 PDF 强调色
- 支持 A4 / Letter、横向 / 纵向、三档页边距
- 一键导出 PDF，文稿内容始终在本机处理

## 环境要求

- Windows 10 或 Windows 11（x64）
- [.NET 8 SDK](https://dotnet.microsoft.com/download/dotnet/8.0)（仅开发和构建时需要）
- Microsoft Edge WebView2 Runtime（Windows 10/11 通常已安装）

> 轻量发布版依赖目标电脑上的 .NET 8 Desktop Runtime。若希望目标电脑无需安装 .NET，可使用下方的完全独立发布命令，但 EXE 会明显增大。

## 开发运行

```powershell
dotnet restore
dotnet run
```

也可以运行：

```powershell
.\build.ps1
```

## 生成轻量单文件 EXE

```powershell
.\publish.ps1
```

输出位置：

```text
dist\InkstonePdf.exe
```

目标电脑需要安装 .NET 8 Desktop Runtime 和 WebView2 Runtime。

## 生成完全独立的 EXE

```powershell
dotnet publish .\InkstonePdf.csproj `
  -c Release `
  -r win-x64 `
  --self-contained true `
  -p:PublishSingleFile=true `
  -p:IncludeNativeLibrariesForSelfExtract=true `
  -o .\publish-standalone
```

完全独立版不依赖目标电脑的 .NET Runtime，但仍使用系统 WebView2；文件体积会比轻量版大得多。

## 项目结构

```text
InkstonePdf.csproj          项目与发布配置
App.xaml                    WPF 应用入口
MainWindow.xaml             WebView2 桌面窗口
MainWindow.xaml.cs          文件选择、消息桥接和 PDF 导出
MarkdownDocumentRenderer.cs Markdown 解析与本地图片嵌入
AppMessage.cs               前后端消息读取辅助
web/index.html              内嵌的完整 HTML 界面
build.ps1                   开发构建脚本
publish.ps1                 轻量单文件发布脚本
```

## 当前边界

- 为避免 Markdown 中的原始 HTML 注入应用界面，原始 HTML 标签默认不会渲染。
- 拖入文件时，浏览器安全模型无法获得原文件目录，因此相对路径图片只在“点击选择文件”的方式下自动嵌入。
- 网络图片会在本机下载后嵌入 PDF；单张图片最大 25 MB，下载超时或格式无法识别时会在导出后给出提示。
- Mermaid、LaTeX 数学公式和代码语法高亮尚未加入第一版。
