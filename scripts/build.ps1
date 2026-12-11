<#
.SYNOPSIS
    scripts/build.ps1 [-Target esp32s3] —— 调 bootstrap 后执行 idf.py -B build build，透传 exit code。
#>
[CmdletBinding()]
param(
    [string]$Target = 'esp32s3'
)

$ErrorActionPreference = 'Stop'

$RepoRoot   = Split-Path -Parent $PSScriptRoot
$ProjectDir = Join-Path $RepoRoot 'firmware'

. (Join-Path $PSScriptRoot 'bootstrap.ps1')

if (-not (Test-Path $ProjectDir)) {
    Write-Host "[build] 失败：找不到工程目录 $ProjectDir" -ForegroundColor Red
    exit 1
}

$null = Initialize-EspIdfEnvironment
$env:IDF_TARGET = $Target

$launcher = Get-IdfPyLauncher
if (-not $launcher) {
    Write-Host "[build] 失败：idf.py 启动器不可用，请先运行 scripts/bootstrap.ps1 排查" -ForegroundColor Red
    exit 1
}

# -B 的相对路径是相对"当前目录"而不是 --project-dir，所以这里给绝对路径，
# 保证产物落在 firmware/build（verify.ps1 与验收标准都按这个位置查 .bin）
$BuildDir = Join-Path $ProjectDir 'build'
# --no-hints：idf.py 默认用 PIPE 捕获 cmake/ninja 输出来生成"提示"，
# 受限环境里管道子进程会被拒（PermissionError WinError 5）；--no-hints 改用
# 继承 stdio，效果对构建结果没有任何影响。
$idfArgs = @('--no-hints', '--project-dir', $ProjectDir, '-B', $BuildDir, 'build')

Write-Host "[build] IDF_PATH = $env:IDF_PATH"
Write-Host "[build] target   = $Target"
Write-Host "[build] 工程     = $ProjectDir"
Write-Host "[build] 命令     = idf.py $($idfArgs -join ' ')"
Write-Host "[build] 开始构建（首次 2-6 分钟）..."

$start = Get-Date
Push-Location $RepoRoot
try {
    & $launcher.Python $launcher.Script @idfArgs
    $code = $LASTEXITCODE
} finally {
    Pop-Location
}
$cost = [math]::Round(((Get-Date) - $start).TotalSeconds, 1)

if ($code -ne 0) {
    Write-Host "[build] 失败：exit=$code（耗时 $cost 秒）" -ForegroundColor Red
    exit $code
}

$bins = @(Get-ChildItem -Path $BuildDir -Filter '*.bin' -File -ErrorAction SilentlyContinue)
if ($bins.Count -eq 0) {
    Write-Host "[build] 失败：exit=0 但 $BuildDir 下没有 .bin" -ForegroundColor Red
    exit 1
}

Write-Host "[build] 成功：exit=0（耗时 $cost 秒）" -ForegroundColor Green
foreach ($bin in $bins) {
    Write-Host ("[build]   {0}  {1} 字节" -f $bin.Name, $bin.Length)
}

$sdkconfig = Join-Path $ProjectDir 'sdkconfig'
if (Test-Path $sdkconfig) {
    $targetLine = Select-String -Path $sdkconfig -Pattern '^CONFIG_IDF_TARGET="(.+)"$' -ErrorAction SilentlyContinue
    if ($targetLine) {
        Write-Host "[build] sdkconfig target = $($targetLine.Matches[0].Groups[1].Value)"
    }
}
exit 0
