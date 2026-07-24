param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Debug"
)

$ErrorActionPreference = "Stop"
$nativeBuild = Join-Path $PSScriptRoot "build-native.ps1"
& $nativeBuild -Configuration $Configuration
