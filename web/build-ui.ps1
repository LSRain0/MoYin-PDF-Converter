$ErrorActionPreference = "Stop"
$webDirectory = $PSScriptRoot
$projectRoot = Split-Path $webDirectory -Parent
$outputPath = Join-Path $projectRoot "native\generated\web-ui.html"

$node = Get-Command node -ErrorAction SilentlyContinue
if ($node) {
    & node (Join-Path $webDirectory "build-ui.mjs")
    if ($LASTEXITCODE -ne 0) {
        throw "UI assemble failed, exit: $LASTEXITCODE"
    }
    return
}

$shell = [System.IO.File]::ReadAllText((Join-Path $webDirectory "index.html"))
$cssMarker = "/*__INKSTONE_APP_CSS__*/"
$jsMarker = "/*__INKSTONE_APP_JS__*/"
if (-not $shell.Contains($cssMarker) -or -not $shell.Contains($jsMarker)) {
    throw "web/index.html missing assemble markers"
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
    throw "Assembled page still has export or markers"
}
$doctypeAt = $page.ToLowerInvariant().IndexOf("<!doctype html>")
$katexCssAt = $page.IndexOf("__INKSTONE_KATEX_CSS__")
$katexJsAt = $page.IndexOf("__INKSTONE_KATEX_JS__")
if ($doctypeAt -ne 0 -or $katexCssAt -lt 0 -or $katexJsAt -lt $doctypeAt) {
    throw "KaTeX placeholders must remain after DOCTYPE for NavigateToString"
}
if (-not $page.Contains("function buildMathExtensions")) {
    throw "Assembled page missing buildMathExtensions"
}

$outputDirectory = Split-Path $outputPath -Parent
New-Item -ItemType Directory -Path $outputDirectory -Force | Out-Null
$encoding = New-Object System.Text.UTF8Encoding($false)
[System.IO.File]::WriteAllText($outputPath, $page, $encoding)
Write-Host "UI assembled: $outputPath"
