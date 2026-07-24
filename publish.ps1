param(
    [string]$OutputDirectory = (Join-Path $PSScriptRoot "dist")
)

$ErrorActionPreference = "Stop"
$nativeBuild = Join-Path $PSScriptRoot "build-native.ps1"
$outputExecutable = Join-Path $OutputDirectory "InkstonePdf.exe"

& $nativeBuild -Configuration Release -OutputDirectory $OutputDirectory

if (-not (Test-Path -LiteralPath $outputExecutable)) {
    throw "原生构建没有生成预期文件：$outputExecutable"
}

$sizeMiB = [Math]::Round(
    (Get-Item -LiteralPath $outputExecutable).Length / 1MB,
    2
)
Write-Host "发布完成：$outputExecutable（$sizeMiB MiB）"
