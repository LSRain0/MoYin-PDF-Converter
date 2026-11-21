# 编译并运行原生单元测试。测试程序用 -mconsole 单独链接，与 -mwindows
# 的发布 EXE 互不影响。
#   pwsh -File tests\run-native-tests.ps1

param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Debug"
)

$ErrorActionPreference = "Stop"
$projectRoot = Split-Path -Parent $PSScriptRoot
$nativeDirectory = Join-Path $projectRoot "native"
$objectDirectory = Join-Path $nativeDirectory "obj"
$testExecutable = Join-Path $objectDirectory "cli_options_test.exe"

$optimizationFlags = if ($Configuration -eq "Release") {
    @("-O2", "-DNDEBUG")
}
else {
    @("-O0", "-g")
}

New-Item -ItemType Directory -Path $objectDirectory -Force | Out-Null

& g++.exe `
    -std=c++20 `
    -fms-extensions `
    -mconsole `
    -DUNICODE `
    -D_UNICODE `
    -Wall `
    -Wextra `
    -Wpedantic `
    @optimizationFlags `
    "-I$nativeDirectory" `
    (Join-Path $PSScriptRoot "native\cli_options_test.cpp") `
    (Join-Path $nativeDirectory "cli_options.cpp") `
    -o $testExecutable `
    -static `
    -static-libgcc
if ($LASTEXITCODE -ne 0) {
    throw "Native test compile failed, exit: $LASTEXITCODE"
}

& $testExecutable
if ($LASTEXITCODE -ne 0) {
    throw "cli_options tests failed, exit: $LASTEXITCODE"
}

Write-Host "Native tests passed: $testExecutable"
