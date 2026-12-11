<#
.SYNOPSIS
    scripts/flash.ps1 -Port COMx —— 先构建，再烧录（idf.py -p COMx flash）。
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$Port,

    [string]$Target = 'esp32s3',

    [int]$BaudRate = 921600,

    [switch]$NoBuild
)

$ErrorActionPreference = 'Stop'

$RepoRoot   = Split-Path -Parent $PSScriptRoot
$ProjectDir = Join-Path $RepoRoot 'firmware'
$psExe      = $null

. (Join-Path $PSScriptRoot 'bootstrap.ps1')
$psExe = Get-PowerShellHostExe

if (-not $NoBuild) {
    Write-Host "[flash] 先构建（scripts/build.ps1 -Target $Target）..."
    # build.ps1 会 exit，必须跑在子进程里，否则会把本脚本一起结束
    & $psExe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'build.ps1') -Target $Target
    $buildCode = $LASTEXITCODE
    if ($buildCode -ne 0) {
        Write-Host "[flash] 构建失败（exit=$buildCode），不烧录" -ForegroundColor Red
        exit $buildCode
    }
} else {
    Write-Host "[flash] 跳过构建（-NoBuild）"
}

$null = Initialize-EspIdfEnvironment
$env:IDF_TARGET = $Target
$launcher = Get-IdfPyLauncher
if (-not $launcher) {
    Write-Host "[flash] 失败：idf.py 启动器不可用" -ForegroundColor Red
    exit 1
}

$portClean = $Port.Trim().ToUpperInvariant()
Write-Host "[flash] 端口 = $portClean，波特率 = $BaudRate"

$idfArgs = @('--no-hints', '--project-dir', $ProjectDir, '-B', (Join-Path $ProjectDir 'build'), '-p', $portClean, '-b', "$BaudRate", 'flash')
Write-Host "[flash] 命令 = idf.py $($idfArgs -join ' ')"
Write-Host "[flash] 开始烧录（按住 BOOT 再点 RST 可进下载模式）..."

Push-Location $RepoRoot
try {
    & $launcher.Python $launcher.Script @idfArgs
    $code = $LASTEXITCODE
} finally {
    Pop-Location
}

if ($code -eq 0) {
    Write-Host "[flash] 烧录成功（exit=0）" -ForegroundColor Green
    Write-Host "[flash] 下一步：$(Get-PowerShellCommandName) -NoProfile -File scripts/monitor.ps1 -Port $portClean"
} else {
    Write-Host "[flash] 烧录失败：exit=$code" -ForegroundColor Red
    Write-Host "[flash] 排查：端口是否被占用 / 数据线是否只供电 / 是否装了 CP210x 或 CH343 驱动"
}
exit $code
