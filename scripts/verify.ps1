<#
.SYNOPSIS
    scripts/verify.ps1 [-Fast] —— 反馈子系统门禁。
    默认跑 V1 + V2；-Fast 只跑 V1（不编译）。
    V1：(1) 必需文件清单 (2) AGENTS.md 相对 .md 链接目标存在 (3) 契约单测
    V2：scripts/build.ps1 退出码 0
    每项打印 PASS/FAIL/PENDING，任一 FAIL -> 退出码 1。
#>
[CmdletBinding()]
param(
    [switch]$Fast
)

$ErrorActionPreference = 'Stop'

$RepoRoot = Split-Path -Parent $PSScriptRoot

. (Join-Path $PSScriptRoot 'bootstrap.ps1')

$script:Failures = 0
$script:Passes   = 0
$script:Pendings = 0

function Write-Result {
    param(
        [ValidateSet('PASS', 'FAIL', 'PENDING')]
        [string]$Status,
        [string]$Id,
        [string]$Message
    )
    switch ($Status) {
        'PASS'    { $script:Passes++;   Write-Host ("[PASS]    {0} {1}" -f $Id, $Message) -ForegroundColor Green }
        'FAIL'    { $script:Failures++; Write-Host ("[FAIL]    {0} {1}" -f $Id, $Message) -ForegroundColor Red }
        'PENDING' { $script:Pendings++; Write-Host ("[PENDING] {0} {1}" -f $Id, $Message) -ForegroundColor Yellow }
    }
}

$RequiredFiles = @(
    'AGENTS.md'
    'README.md'
    'PROGRESS.md'
    '.gitignore'
    'docs/architecture.md'
    'docs/api-contract.md'
    'docs/toolchain.md'
    'docs/pinmap.md'
    'docs/bom-and-enclosure.md'
    'docs/decisions.md'
    'docs/verification.md'
    'scripts/bootstrap.ps1'
    'scripts/build.ps1'
    'scripts/flash.ps1'
    'scripts/monitor.ps1'
    'scripts/verify.ps1'
    'firmware/CMakeLists.txt'
    'firmware/sdkconfig.defaults'
    'firmware/main/CMakeLists.txt'
    'firmware/main/main.c'
    'tools/mock_server/time_mock.py'
    'tools/mock_server/weather_mock.py'
    'tools/mock_server/contract_test.py'
    '.devcontainer/devcontainer.json'
)

Write-Host "==============================================="
Write-Host " ESP32 天气时钟 —— $(if ($Fast) { 'V1（-Fast，不编译）' } else { 'V1 + V2' })"
Write-Host " 仓库根 = $RepoRoot"
Write-Host " 宿主   = Windows PowerShell $($PSVersionTable.PSVersion)"
Write-Host "==============================================="

# ---------------------------------------------------------------------------
# V1-1 必需文件清单
# ---------------------------------------------------------------------------
$missing = @()
foreach ($rel in $RequiredFiles) {
    $full = Join-Path $RepoRoot $rel
    if (-not (Test-Path -LiteralPath $full -PathType Leaf)) {
        $missing += $rel
    }
}
$foundCount = $RequiredFiles.Count - $missing.Count
if ($missing.Count -eq 0) {
    Write-Result -Status 'PASS' -Id 'V1-1' -Message "必需文件清单 $foundCount/$($RequiredFiles.Count) 全部存在"
} else {
    Write-Result -Status 'FAIL' -Id 'V1-1' -Message "必需文件缺失 $($missing.Count)/$($RequiredFiles.Count)："
    foreach ($m in $missing) { Write-Host "            - $m" -ForegroundColor Red }
}

# ---------------------------------------------------------------------------
# V1-2 AGENTS.md 里的相对 .md 链接目标必须存在
# ---------------------------------------------------------------------------
$agentsMd = Join-Path $RepoRoot 'AGENTS.md'
if (-not (Test-Path -LiteralPath $agentsMd)) {
    Write-Result -Status 'FAIL' -Id 'V1-2' -Message 'AGENTS.md 不存在，无法检查文档链接'
} else {
    $content = Get-Content -LiteralPath $agentsMd -Raw
    $linkPattern = '\]\(([^)\s]+)\)'
    $targets = @()
    foreach ($m in [regex]::Matches($content, $linkPattern)) {
        $target = $m.Groups[1].Value
        if ($target -match '^(https?:|mailto:|#)') { continue }
        if ($target -notmatch '\.md(#.*)?$') { continue }
        $path = ($target -split '#')[0]
        if ($targets -notcontains $path) { $targets += $path }
    }
    $brokenLinks = @()
    foreach ($t in $targets) {
        $full = Join-Path $RepoRoot $t
        if (-not (Test-Path -LiteralPath $full -PathType Leaf)) { $brokenLinks += $t }
    }
    if ($targets.Count -eq 0) {
        Write-Result -Status 'PASS' -Id 'V1-2' -Message 'AGENTS.md 中未发现相对 .md 链接（无可检查项）'
    } elseif ($brokenLinks.Count -eq 0) {
        Write-Result -Status 'PASS' -Id 'V1-2' -Message "AGENTS.md 相对 .md 链接 $($targets.Count) 条全部可达"
    } else {
        Write-Result -Status 'FAIL' -Id 'V1-2' -Message "AGENTS.md 有 $($brokenLinks.Count)/$($targets.Count) 条链接目标缺失："
        foreach ($b in $brokenLinks) { Write-Host "            - $b" -ForegroundColor Red }
    }
}

# ---------------------------------------------------------------------------
# V1-3 契约单测（tools/mock_server/contract_test.py）
# ---------------------------------------------------------------------------
$contractTest = Join-Path $RepoRoot 'tools/mock_server/contract_test.py'
if (-not (Test-Path -LiteralPath $contractTest -PathType Leaf)) {
    Write-Result -Status 'PENDING' -Id 'V1-3' -Message 'tools/mock_server/contract_test.py 尚未交付（契约层由子代理 C 并行交付）'
} else {
    $pythonCmd = Get-Command -Name 'python' -ErrorAction SilentlyContinue
    if (-not $pythonCmd) {
        Write-Result -Status 'FAIL' -Id 'V1-3' -Message '找不到 python，无法运行契约单测'
    } else {
        # unittest 会把进度写到 stderr；在 EAP=Stop 下 2>&1 会变成
        # NativeCommandError 并被当成致命错误，导致脚本中途退出、结果行不打印。
        # 这里局部降级为 Continue，只用 $LASTEXITCODE 判 PASS/FAIL。
        $prevEap = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        Push-Location $RepoRoot
        try {
            $out = & $pythonCmd.Source 'tools/mock_server/contract_test.py' 2>&1
            $code = $LASTEXITCODE
        } finally {
            Pop-Location
            $ErrorActionPreference = $prevEap
        }
        if ($null -eq $code) { $code = 1 }
        if ($code -eq 0) {
            Write-Result -Status 'PASS' -Id 'V1-3' -Message '契约单测通过（tools/mock_server/contract_test.py）'
        } else {
            Write-Result -Status 'FAIL' -Id 'V1-3' -Message "契约单测失败 exit=$code"
            foreach ($line in ($out | Select-Object -Last 25)) { Write-Host "            $line" -ForegroundColor Red }
        }
    }
}

# ---------------------------------------------------------------------------
# V2 编译
# ---------------------------------------------------------------------------
if ($Fast) {
    Write-Host "[SKIP]    V2 编译未执行（-Fast 只跑 V1）" -ForegroundColor DarkGray
} else {
    Write-Host "[RUN]     V2 编译：scripts/build.ps1（首次 2-6 分钟）..." -ForegroundColor Cyan
    $psExe = Get-PowerShellHostExe
    $logFile = Join-Path ([System.IO.Path]::GetTempPath()) ("weather-clock-build-{0}.log" -f (Get-Date -Format 'yyyyMMdd-HHmmss'))
    & $psExe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'build.ps1') *> $logFile
    $buildCode = $LASTEXITCODE

    foreach ($line in (Get-Content -LiteralPath $logFile -Tail 12 -ErrorAction SilentlyContinue)) {
        Write-Host "            $line" -ForegroundColor DarkGray
    }

    if ($buildCode -eq 0) {
        $bins = @(Get-ChildItem -Path (Join-Path $RepoRoot 'firmware/build') -Filter '*.bin' -File -ErrorAction SilentlyContinue)
        Write-Result -Status 'PASS' -Id 'V2' -Message "build.ps1 exit=0，生成 $($bins.Count) 个 .bin"
    } else {
        Write-Result -Status 'FAIL' -Id 'V2' -Message "build.ps1 exit=$buildCode（完整日志：$logFile）"
    }
}

# ---------------------------------------------------------------------------
# 汇总
# ---------------------------------------------------------------------------
Write-Host "-----------------------------------------------"
Write-Host ("合计：PASS={0}  FAIL={1}  PENDING={2}" -f $script:Passes, $script:Failures, $script:Pendings)
if ($script:Failures -gt 0) {
    Write-Host "门禁未通过：修掉 FAIL 再继续（PENDING 不阻塞）" -ForegroundColor Red
    exit 1
}
Write-Host "门禁通过" -ForegroundColor Green
exit 0
