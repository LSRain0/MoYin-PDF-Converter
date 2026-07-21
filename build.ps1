param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Debug"
)

$ErrorActionPreference = "Stop"
$projectPath = Join-Path $PSScriptRoot "InkstonePdf.csproj"

if (-not (Get-Command dotnet -ErrorAction SilentlyContinue)) {
    throw "未找到 dotnet。请先安装 .NET 8 SDK：https://dotnet.microsoft.com/download/dotnet/8.0"
}

$installedSdks = dotnet --list-sdks
if (-not $installedSdks) {
    throw "检测到 .NET Runtime，但没有 SDK。请先安装 .NET 8 SDK。"
}

dotnet restore $projectPath
dotnet build $projectPath --configuration $Configuration --no-restore
