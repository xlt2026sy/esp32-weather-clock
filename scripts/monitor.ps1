<#
.SYNOPSIS
    scripts/monitor.ps1 -Port COMx —— 串口监视（idf.py -p COMx monitor），Ctrl+] 退出。
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$Port,

    [int]$BaudRate = 115200
)

$ErrorActionPreference = 'Stop'

$RepoRoot   = Split-Path -Parent $PSScriptRoot
$ProjectDir = Join-Path $RepoRoot 'firmware'

. (Join-Path $PSScriptRoot 'bootstrap.ps1')

$null = Initialize-EspIdfEnvironment
$launcher = Get-IdfPyLauncher
if (-not $launcher) {
    Write-Host "[monitor] 失败：idf.py 启动器不可用" -ForegroundColor Red
    exit 1
}

$portClean = $Port.Trim().ToUpperInvariant()
Write-Host "[monitor] 端口 = $portClean，波特率 = $BaudRate"
Write-Host "[monitor] 进入监视器：退出请按 Ctrl+]" -ForegroundColor Yellow
Write-Host "[monitor] 提示：看到 Guru Meditation 或重启循环，先查供电与 8MB flash 配置"

$idfArgs = @('--no-hints', '--project-dir', $ProjectDir, '-B', (Join-Path $ProjectDir 'build'), '-p', $portClean, '-b', "$BaudRate", 'monitor')

Push-Location $RepoRoot
try {
    & $launcher.Python $launcher.Script @idfArgs
    $code = $LASTEXITCODE
} finally {
    Pop-Location
}

Write-Host "[monitor] 已退出（exit=$code）"
exit $code
