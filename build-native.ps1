param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release",
    [string]$OutputDirectory = (Join-Path $PSScriptRoot "native\build")
)

$ErrorActionPreference = "Stop"
$nativeDirectory = Join-Path $PSScriptRoot "native"
$generatedDirectory = Join-Path $nativeDirectory "generated"
$objectDirectory = Join-Path $nativeDirectory "obj"
$dependencyProject = Join-Path $nativeDirectory "WebView2Dependencies.csproj"
$webView2Version = "1.0.4078.44"

foreach ($command in @("dotnet", "g++", "windres")) {
    if (-not (Get-Command $command -ErrorAction SilentlyContinue)) {
        throw "Missing $command. Native build needs .NET 8 SDK (WebView2 restore) and MinGW-w64."
    }
}

$compilerPath = (Get-Command "g++.exe").Source
$mingwRoot = Split-Path (Split-Path $compilerPath -Parent) -Parent
$staticCppRuntime = Join-Path $mingwRoot "lib\libstdc++.a"
if (-not (Test-Path -LiteralPath $staticCppRuntime)) {
    throw "Missing MinGW static C++ runtime: $staticCppRuntime"
}

dotnet restore $dependencyProject --locked-mode

$globalPackagesLine = dotnet nuget locals global-packages --list
$globalPackagesDirectory = ($globalPackagesLine -replace "^global-packages:\s*", "").Trim()
$webView2Root = Join-Path $globalPackagesDirectory "microsoft.web.webview2\$webView2Version"
$webView2Header = Join-Path $webView2Root "build\native\include\WebView2.h"
$webView2Loader = Join-Path $webView2Root "build\native\x64\WebView2Loader.dll"

if (-not (Test-Path -LiteralPath $webView2Header) -or
    -not (Test-Path -LiteralPath $webView2Loader)) {
    throw "WebView2 SDK restore incomplete: $webView2Root"
}

New-Item -ItemType Directory -Path $generatedDirectory, $objectDirectory, $OutputDirectory -Force | Out-Null
Copy-Item -LiteralPath $webView2Header -Destination (Join-Path $generatedDirectory "WebView2.h") -Force
Copy-Item -LiteralPath $webView2Loader -Destination (Join-Path $generatedDirectory "WebView2Loader.dll") -Force

& (Join-Path $PSScriptRoot "web\build-ui.ps1")

$resourceObject = Join-Path $objectDirectory "resources.o"
$outputExecutable = Join-Path $OutputDirectory "InkstonePdf.exe"

Push-Location $nativeDirectory
try {
    & windres.exe `
        --input "resources.rc" `
        --output $resourceObject `
        --output-format=coff
    if ($LASTEXITCODE -ne 0) {
        throw "Resource compile failed, exit: $LASTEXITCODE"
    }

    $optimizationFlags = if ($Configuration -eq "Release") {
        @("-O2", "-s", "-DNDEBUG")
    } else {
        @("-O0", "-g")
    }

    $compilerArguments = @(
        "-std=c++20",
        "-fms-extensions",
        "-municode",
        "-mwindows",
        "-DUNICODE",
        "-D_UNICODE",
        "-Wall",
        "-Wextra",
        "-Wpedantic",
        "-ffunction-sections",
        "-fdata-sections"
    ) + $optimizationFlags + @(
        "-Igenerated",
        "main.cpp",
        "cli_options.cpp",
        "console_io.cpp",
        $resourceObject,
        "-o",
        $outputExecutable,
        "-static",
        "-static-libgcc",
        "-Wl,--gc-sections",
        $staticCppRuntime,
        "-lole32",
        "-lshell32",
        "-lcomdlg32",
        "-lshlwapi",
        "-luuid"
    )

    & g++.exe @compilerArguments
    if ($LASTEXITCODE -ne 0) {
        throw "Native compile failed, exit: $LASTEXITCODE"
    }
}
finally {
    Pop-Location
}

Write-Host "Native build done: $outputExecutable"
