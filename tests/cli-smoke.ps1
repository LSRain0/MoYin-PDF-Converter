# 端到端 CLI 冒烟测试（CLI-08）。需要 Windows 与 WebView2 Runtime。
#   pwsh -File tests\cli-smoke.ps1
# 每个用例都带超时保护，挂起会判失败而不是卡死整个脚本。

param(
    [string]$Executable = (Join-Path $PSScriptRoot "..\native\build\InkstonePdf.exe")
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path -LiteralPath $Executable)) {
    throw "找不到可执行文件：$Executable（先运行 .\build.ps1）"
}
$Executable = (Resolve-Path -LiteralPath $Executable).Path

$script:work = Join-Path ([System.IO.Path]::GetTempPath()) "inkstone-cli-smoke"
$script:passed = 0
$script:failed = 0

function Remove-Work {
    if (Test-Path -LiteralPath $script:work) {
        Remove-Item -LiteralPath $script:work -Recurse -Force
    }
    New-Item -ItemType Directory -Path $script:work -Force | Out-Null
}

function Invoke-Cli {
    param(
        [Parameter(Mandatory)][string[]]$Arguments,
        [int]$TimeoutSeconds = 180
    )
    $stdout = Join-Path $script:work "stdout.txt"
    $stderr = Join-Path $script:work "stderr.txt"
    Remove-Item -LiteralPath $stdout, $stderr -ErrorAction SilentlyContinue
    # PowerShell 5.1 的 Start-Process -ArgumentList 不给含空格的参数加引号，
    # 项目路径含空格时会被拆成多个输入，这里自己补上。
    $quoted = $Arguments | ForEach-Object {
        if ($_ -match '\s') { '"' + $_ + '"' } else { $_ }
    }
    $process = Start-Process -FilePath $Executable -ArgumentList $quoted `
        -PassThru -RedirectStandardOutput $stdout -RedirectStandardError $stderr
    $process | Wait-Process -Timeout $TimeoutSeconds -ErrorAction SilentlyContinue
    if (-not $process.HasExited) {
        $process | Stop-Process -Force
        throw "CLI 超过 $TimeoutSeconds 秒未退出：$($Arguments -join ' ')"
    }
    return [pscustomobject]@{
        ExitCode = $process.ExitCode
        StdOut   = if (Test-Path -LiteralPath $stdout) { Get-Content -LiteralPath $stdout -Raw } else { "" }
        StdErr   = if (Test-Path -LiteralPath $stderr) { Get-Content -LiteralPath $stderr -Raw } else { "" }
    }
}

function Check {
    param(
        [Parameter(Mandatory)][string]$Name,
        [Parameter(Mandatory)][bool]$Condition,
        [string]$Detail = ""
    )
    if ($Condition) {
        $script:passed += 1
        Write-Host "  PASS  $Name"
    }
    else {
        $script:failed += 1
        Write-Host "  FAIL  $Name  $Detail"
    }
}

function Test-PdfHeader {
    param([string]$Path)
    if (-not (Test-Path -LiteralPath $Path)) {
        return $false
    }
    $bytes = [System.IO.File]::ReadAllBytes($Path)
    if ($bytes.Length -lt 5) {
        return $false
    }
    return [System.Text.Encoding]::ASCII.GetString($bytes[0..4]) -eq "%PDF-"
}

$fixture = Join-Path $PSScriptRoot "..\tests\fixtures\regression.md"
$fixture = (Resolve-Path -LiteralPath $fixture).Path
Remove-Work

Write-Host "== 帮助与版本 =="
$result = Invoke-Cli -Arguments @("--version")
Check "退出码为 0" ($result.ExitCode -eq 0) "exit=$($result.ExitCode)"
Check "stdout 非空且含产品名" ($result.StdOut -match "InkstonePdf") "stdout=$($result.StdOut)"

$result = Invoke-Cli -Arguments @("--help")
Check "退出码为 0" ($result.ExitCode -eq 0) "exit=$($result.ExitCode)"
Check "stdout 含用法" ($result.StdOut -match "convert") "stdout 长度=$($result.StdOut.Length)"

$result = Invoke-Cli -Arguments @("--nope")
Check "未知选项退出码为 2" ($result.ExitCode -eq 2) "exit=$($result.ExitCode)"
Check "stderr 含选项名" ($result.StdErr -match "nope") "stderr=$($result.StdErr)"

Write-Host "== 单文件转换 =="
$target = Join-Path $script:work "x.pdf"
$result = Invoke-Cli -Arguments @("convert", $fixture, "-o", $target)
Check "退出码为 0" ($result.ExitCode -eq 0) "exit=$($result.ExitCode)"
Check "输出以 %PDF- 开头" (Test-PdfHeader $target)
Check "输出大于 20 KB" ((Get-Item -LiteralPath $target).Length -gt 20KB) "$((Get-Item -LiteralPath $target).Length)"

$result = Invoke-Cli -Arguments @("convert", $fixture, "-o", $target, "--json")
Check "--json 退出码为 0" ($result.ExitCode -eq 0) "exit=$($result.ExitCode)"
try {
    $parsed = $result.StdOut | ConvertFrom-Json
    $jsonOk = $true
}
catch {
    $jsonOk = $false
}
Check "--json 输出可解析" $jsonOk "stdout=$($result.StdOut)"
if ($jsonOk) {
    Check "ok 为 true" ($parsed.ok -eq $true)
    Check "failedImages 为 0" ($parsed.results[0].failedImages -eq 0) "$($parsed.results[0].failedImages)"
    Check "status 为 success" ($parsed.results[0].status -eq "success") "$($parsed.results[0].status)"
}

Write-Host "== 失败路径 =="
$missing = Join-Path $script:work "missing.md"
$result = Invoke-Cli -Arguments @("convert", $missing, "-o", (Join-Path $script:work "m.pdf"))
Check "输入不存在退出码为 3" ($result.ExitCode -eq 3) "exit=$($result.ExitCode)"

$nested = Join-Path $script:work "newdir\sub"
$result = Invoke-Cli -Arguments @("convert", $fixture, "--out-dir", $nested)
Check "输出目录不存在时退出码为 0" ($result.ExitCode -eq 0) "exit=$($result.ExitCode)"
Check "输出目录被创建" (Test-Path -LiteralPath (Join-Path $nested "regression.pdf"))

$locked = Join-Path $script:work "locked.pdf"
Invoke-Cli -Arguments @("convert", $fixture, "-o", $locked) | Out-Null
$before = (Get-Item -LiteralPath $locked).LastWriteTime
Start-Sleep -Milliseconds 1100
$result = Invoke-Cli -Arguments @("convert", $fixture, "-o", $locked, "--no-overwrite")
Check "--no-overwrite 退出码为 4" ($result.ExitCode -eq 4) "exit=$($result.ExitCode)"
Check "原文件修改时间未变" ((Get-Item -LiteralPath $locked).LastWriteTime -eq $before)

Write-Host "== 部分渲染与严格模式 =="
$partialSource = Join-Path $script:work "missing-image.md"
"# 图片缺失`r`n`r`n![缺失](nope.png)`r`n" | Set-Content -LiteralPath $partialSource -Encoding UTF8
$partialTarget = Join-Path $script:work "partial.pdf"
$result = Invoke-Cli -Arguments @("convert", $partialSource, "-o", $partialTarget, "--json")
Check "含缺失图片默认退出码为 0" ($result.ExitCode -eq 0) "exit=$($result.ExitCode)"
try {
    $parsedPartial = $result.StdOut | ConvertFrom-Json
    Check "status 为 partial" ($parsedPartial.results[0].status -eq "partial") "$($parsedPartial.results[0].status)"
}
catch {
    Check "status 为 partial" $false "JSON 解析失败"
}

$result = Invoke-Cli -Arguments @("convert", $partialSource, "-o", $partialTarget, "--strict")
Check "--strict 退出码为 7" ($result.ExitCode -eq 7) "exit=$($result.ExitCode)"
Check "--strict 下 PDF 仍写出" (Test-PdfHeader $partialTarget)

Write-Host "== 中文文件名与带空格路径 =="
$spaceDirectory = Join-Path $script:work "我的 文档"
New-Item -ItemType Directory -Path $spaceDirectory -Force | Out-Null
$chineseSource = Join-Path $spaceDirectory "中文 笔记.md"
"# 中文标题`r`n`r`n正文。" | Set-Content -LiteralPath $chineseSource -Encoding UTF8
$result = Invoke-Cli -Arguments @("convert", $chineseSource)
Check "中文文件名与空格路径退出码为 0" ($result.ExitCode -eq 0) "exit=$($result.ExitCode)"
Check "中文 PDF 已生成" (Test-PdfHeader (Join-Path $spaceDirectory "中文 笔记.pdf"))

Write-Host "== 批量 =="
$batch = Join-Path $script:work "batch"
New-Item -ItemType Directory -Path $batch -Force | Out-Null
"# 甲" | Set-Content -LiteralPath (Join-Path $batch "a.md") -Encoding UTF8
"# 乙" | Set-Content -LiteralPath (Join-Path $batch "b.md") -Encoding UTF8
$batchOut = Join-Path $batch "pdf"
$result = Invoke-Cli -Arguments @("convert", (Join-Path $batch "a.md"), (Join-Path $batch "b.md"), "--out-dir", $batchOut)
Check "两个输入退出码为 0" ($result.ExitCode -eq 0) "exit=$($result.ExitCode)"
Check "生成两个 PDF" ((Test-PdfHeader (Join-Path $batchOut "a.pdf")) -and (Test-PdfHeader (Join-Path $batchOut "b.pdf")))

Write-Host "== 连续运行 =="
$first = Invoke-Cli -Arguments @("convert", $fixture, "-o", $target)
$second = Invoke-Cli -Arguments @("convert", $fixture, "-o", $target)
Check "连续两次都为 0" ($first.ExitCode -eq 0 -and $second.ExitCode -eq 0) "$($first.ExitCode)/$($second.ExitCode)"

Write-Host ""
Write-Host "通过 $script:passed 项，失败 $script:failed 项"
Remove-Work
if ($script:failed -gt 0) {
    exit 1
}
