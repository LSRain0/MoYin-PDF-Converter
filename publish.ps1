param(
    [string]$OutputDirectory = (Join-Path $PSScriptRoot "dist")
)

$ErrorActionPreference = "Stop"
$nativeBuild = Join-Path $PSScriptRoot "build-native.ps1"
$outputExecutable = Join-Path $OutputDirectory "InkstonePdf.exe"

& $nativeBuild -Configuration Release -OutputDirectory $OutputDirectory

if (-not (Test-Path -LiteralPath $outputExecutable)) {
    throw "Native build did not produce expected file: $outputExecutable"
}

$sizeMiB = [Math]::Round((Get-Item -LiteralPath $outputExecutable).Length / 1MB, 2)
Write-Host "Publish done: $outputExecutable ($sizeMiB MiB)"
