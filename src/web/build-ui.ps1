# 把 web/styles 与 web/js 拼成单一 IDR_WEB_UI 页面。
# 有 Node 时走 web/build-ui.mjs（与测试同一实现）；否则用下面的 PowerShell 兜底。
$ErrorActionPreference = "Stop"
$webDirectory = $PSScriptRoot
$projectRoot = Split-Path $webDirectory -Parent
$outputPath = Join-Path $projectRoot "native\generated\web-ui.html"

$node = Get-Command node -ErrorAction SilentlyContinue
if ($node) {
    & node (Join-Path $webDirectory "build-ui.mjs")
    if ($LASTEXITCODE -ne 0) {
        throw "界面拼接失败，退出码：$LASTEXITCODE"
    }
    return
}

$shell = [System.IO.File]::ReadAllText((Join-Path $webDirectory "index.html"))
$cssMarker = "/*__INKSTONE_APP_CSS__*/"
$jsMarker = "/*__INKSTONE_APP_JS__*/"
if (-not $shell.Contains($cssMarker) -or -not $shell.Contains($jsMarker)) {
    throw "web/index.html 缺少界面拼接标记"
}

$css = [System.IO.File]::ReadAllText((Join-Path $webDirectory "styles\app.css"))
$jsFiles = @(
    "math-extensions.js",
    "host-protocol.js",
    "sanitize.js",
    "host.js",
    "render.js",
    "app.js"
)
$jsBuilder = New-Object System.Text.StringBuilder
foreach ($fileName in $jsFiles) {
    $source = [System.IO.File]::ReadAllText((Join-Path $webDirectory "js\$fileName"))
    $source = [regex]::Replace($source, "(?m)^export\s+", "")
    [void]$jsBuilder.Append("`n")
    [void]$jsBuilder.Append($source.TrimStart([char]0xFEFF))
    [void]$jsBuilder.Append("`n")
}
$js = $jsBuilder.ToString()
$page = $shell.Replace($cssMarker, $css).Replace($jsMarker, $js)
if ($page -match "(?m)^export\s+" -or $page.Contains($cssMarker) -or $page.Contains($jsMarker)) {
    throw "界面拼接后仍含 export 或拼接标记"
}
$doctypeAt = $page.ToLowerInvariant().IndexOf("<!doctype html>")
$katexCssAt = $page.IndexOf("__INKSTONE_KATEX_CSS__")
$katexJsAt = $page.IndexOf("__INKSTONE_KATEX_JS__")
if ($doctypeAt -ne 0 -or $katexCssAt -lt 0 -or $katexJsAt -lt $doctypeAt) {
    throw "KaTeX 占位符必须留在 DOCTYPE 之后，供 NavigateToString 替换"
}
if (-not $page.Contains("function buildMathExtensions")) {
    throw "拼接页面缺少 buildMathExtensions"
}

$outputDirectory = Split-Path $outputPath -Parent
New-Item -ItemType Directory -Path $outputDirectory -Force | Out-Null
$encoding = New-Object System.Text.UTF8Encoding($false)
[System.IO.File]::WriteAllText($outputPath, $page, $encoding)
Write-Host "界面已拼接：$outputPath"
