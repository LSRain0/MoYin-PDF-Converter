<#
.SYNOPSIS
    生成墨印内置的 KaTeX 资源：katex.min.js 与字体已内联的 katex.min.css。

.DESCRIPTION
    应用界面通过 WebView2 的 NavigateToString 以 about:blank 源载入，
    相对字体的 url(fonts/...) 无法解析，因此这里把 20 个 @font-face 的源
    改写为 base64 内联的 woff2，并移除 woff/ttf 备用源（避免无谓的失败请求）。
    katex.min.js 须经页面占位符 __INKSTONE_KATEX_JS__ 注入（DOCTYPE 之后），
    不可放入 AddScriptToExecuteOnDocumentCreated，否则 quirks 检测会禁用 render。

    本脚本只在更新 KaTeX 版本时手动运行一次；产物提交进 native/vendor/，
    日常构建（build.ps1 / publish.ps1）不依赖它。

.EXAMPLE
    npm pack katex@0.16.45
    tar -xzf katex-0.16.45.tgz
    .\vendor-katex.ps1 -KatexDistDirectory .\package\dist
#>
param(
    [Parameter(Mandatory = $true)]
    [string]$KatexDistDirectory,

    [string]$OutputDirectory = (Join-Path $PSScriptRoot "native\vendor")
)

$ErrorActionPreference = "Stop"

$distDirectory = (Resolve-Path -LiteralPath $KatexDistDirectory).Path
$fontsDirectory = Join-Path $distDirectory "fonts"

foreach ($required in @("katex.min.js", "katex.min.css")) {
    $requiredPath = Join-Path $distDirectory $required
    if (-not (Test-Path -LiteralPath $requiredPath)) {
        throw "KaTeX 发行目录缺少 $required ：$requiredPath"
    }
}

if (-not (Test-Path -LiteralPath $fontsDirectory)) {
    throw "KaTeX 发行目录缺少 fonts 子目录：$fontsDirectory"
}

$cssSource = [System.IO.File]::ReadAllText((Join-Path $distDirectory "katex.min.css"))
$fontPattern = 'url\(fonts/([A-Za-z0-9_\-]+\.woff2)\)'
$fontMatches = [regex]::Matches($cssSource, $fontPattern)
if ($fontMatches.Count -eq 0) {
    throw "katex.min.css 中没有找到 url(fonts/*.woff2)，无法内联字体。"
}

$builder = [System.Text.StringBuilder]::new()
$position = 0
foreach ($match in $fontMatches) {
    [void]$builder.Append($cssSource.Substring($position, $match.Index - $position))

    $fontName = $match.Groups[1].Value
    $fontPath = Join-Path $fontsDirectory $fontName
    if (-not (Test-Path -LiteralPath $fontPath)) {
        throw "缺少字体文件：$fontPath"
    }

    $base64 = [Convert]::ToBase64String([System.IO.File]::ReadAllBytes($fontPath))
    [void]$builder.Append("url(data:font/woff2;base64,$base64)")
    $position = $match.Index + $match.Length
}

[void]$builder.Append($cssSource.Substring($position))
$css = $builder.ToString()

# 移除 woff / ttf 备用源，避免在 about:blank 下产生失败请求。
$css = $css -replace ',url\(fonts/[^)]+\.woff\) format\("woff"\)', ''
$css = $css -replace ',url\(fonts/[^)]+\.ttf\) format\("truetype"\)', ''

if ($css -match 'url\(fonts/') {
    throw "仍然存在未内联的相对字体引用，生成已中止。"
}

$inlineCount = ([regex]::Matches($css, 'data:font/woff2;base64,')).Count
if ($inlineCount -ne $fontMatches.Count) {
    throw "内联字体数量不一致：预期 $($fontMatches.Count)，实际 $inlineCount。"
}

if (-not (Test-Path -LiteralPath $OutputDirectory)) {
    New-Item -ItemType Directory -Path $OutputDirectory -Force | Out-Null
}

$cssOutput = Join-Path $OutputDirectory "katex.min.css"
$jsOutput = Join-Path $OutputDirectory "katex.min.js"
$licenseOutput = Join-Path $OutputDirectory "KATEX-LICENSE.txt"
$versionOutput = Join-Path $OutputDirectory "KATEX-VERSION.txt"

Copy-Item -LiteralPath (Join-Path $distDirectory "katex.min.js") -Destination $jsOutput -Force
[System.IO.File]::WriteAllText($cssOutput, $css)

$licensePath = Join-Path (Split-Path $distDirectory -Parent) "LICENSE"
if (Test-Path -LiteralPath $licensePath) {
    Copy-Item -LiteralPath $licensePath -Destination $licenseOutput -Force
} else {
    throw "缺少 KaTeX 许可文件：$licensePath"
}

$packageJsonPath = Join-Path (Split-Path $distDirectory -Parent) "package.json"
$version = "未知"
if (Test-Path -LiteralPath $packageJsonPath) {
    $version = (Get-Content -LiteralPath $packageJsonPath -Raw | ConvertFrom-Json).version
}

$versionNotes = @(
    "katex $version",
    "来源：npm pack katex@$version → package/dist（katex.min.js、katex.min.css、fonts/、LICENSE）",
    "生成：.\vendor-katex.ps1 -KatexDistDirectory <package/dist>",
    "改写：katex.min.css 中 $($fontMatches.Count) 个 @font-face 已内联为 data:font/woff2;base64，",
    "      并移除 woff/ttf 备用源（应用以 about:blank 载入，相对字体地址无法解析）。"
) -join [Environment]::NewLine
[System.IO.File]::WriteAllText($versionOutput, $versionNotes + [Environment]::NewLine)

foreach ($output in @($jsOutput, $cssOutput)) {
    $sizeKiB = [Math]::Round((Get-Item -LiteralPath $output).Length / 1KB, 1)
    Write-Host "已生成：$output（$sizeKiB KiB，内联字体 $inlineCount 个）"
}
