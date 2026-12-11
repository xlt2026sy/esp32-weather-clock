<#
.SYNOPSIS
    scripts/bootstrap.ps1 —— 幂等导出 ESP-IDF v5.4.4 构建环境（target esp32s3）。

.DESCRIPTION
    处理本机实测的三个坑：
      坑 1  系统 python 是 3.13，而 IDF 的 venv 是 3.11
            -> 先把 C:\Espressif\tools\idf-python\3.11.2 放到 $env:PATH 最前
      坑 2  export.ps1 会 dot-source 临时签名脚本，RemoteSigned 会拦
            -> Set-ExecutionPolicy -Scope Process Bypass -Force
      坑 3  必须先设 $env:IDF_PATH 再点源 export.ps1，否则 idf.py 不可用
    成功标志：IDF_PYTHON_ENV_PATH = C:\Espressif\python_env\idf5.4_py3.11_env

    用法（点源，函数与 $env:* 留在当前进程）：
        . .\scripts\bootstrap.ps1
        Initialize-EspIdfEnvironment
        $launcher = Get-IdfPyLauncher
        & $launcher.Python $launcher.Script --version
    直接运行只打印环境信息，不做后续动作。
#>
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'

$script:Bootstrap_IdfPythonBin  = 'C:\Espressif\tools\idf-python\3.11.2'
$script:Bootstrap_ExpectedPyEnv = 'C:\Espressif\python_env\idf5.4_py3.11_env'
$script:Bootstrap_DefaultIdfPath = 'C:\Espressif\frameworks\esp-idf-v5.4.4'

function Get-EspIdfPath {
    <# 返回可用的 ESP-IDF 目录（含 export.ps1），找不到返回 $null #>
    if ($env:IDF_PATH) {
        $candidate = Join-Path $env:IDF_PATH 'export.ps1'
        if (Test-Path $candidate) { return $env:IDF_PATH }
    }
    if (Test-Path (Join-Path $script:Bootstrap_DefaultIdfPath 'export.ps1')) {
        return $script:Bootstrap_DefaultIdfPath
    }
    return $null
}

function Test-EspIdfEnvironmentReady {
    <# 幂等判据：python 环境路径正确 + idf.py 已可调用 #>
    if ($env:IDF_PYTHON_ENV_PATH -ne $script:Bootstrap_ExpectedPyEnv) { return $false }
    if (-not (Get-Command -Name 'idf.py' -ErrorAction SilentlyContinue)) { return $false }
    return $true
}

function Initialize-EspIdfEnvironment {
    <# 导出 IDF 环境；已就绪时直接返回 $true（幂等） #>

    # 坑 1：python 3.11 必须在 PATH 最前（系统 3.13 会抢走 activate.py）
    if (Test-Path $script:Bootstrap_IdfPythonBin) {
        $rest = @($env:PATH -split ';' | Where-Object { $_ -and ($_ -ne $script:Bootstrap_IdfPythonBin) })
        $env:PATH = $script:Bootstrap_IdfPythonBin + ';' + ($rest -join ';')
    } else {
        Write-Warning "[bootstrap] 找不到 $($script:Bootstrap_IdfPythonBin)，python 版本可能不是 3.11"
    }

    # 坑 4：仓库路径含全角括号（Admin（无密码）），kconfgen 等 Python 工具在 Windows 上
    # 默认按 ANSI 代码页(GBK)读 config.env 里的 UTF-8 路径，会
    # UnicodeDecodeError: 'gbk' codec can't decode。强制 Python 走 UTF-8 模式。
    $env:PYTHONUTF8 = '1'

    # 坑 2：export.ps1 需要进程级 Bypass
    try {
        Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass -Force -ErrorAction Stop
    } catch {
        Write-Warning "[bootstrap] 设置执行策略失败（可能被组策略锁定）：$($_.Exception.Message)"
    }

    if (Test-EspIdfEnvironmentReady) {
        Write-Host "[bootstrap] 环境已就绪，跳过重复导出（幂等）"
        return $true
    }

    # 坑 3：先 IDF_PATH，再点源 export.ps1
    $idfPath = Get-EspIdfPath
    if (-not $idfPath) {
        throw "[bootstrap] 找不到 ESP-IDF 目录（期望 $($script:Bootstrap_DefaultIdfPath) 且含 export.ps1）"
    }
    $env:IDF_PATH = $idfPath
    $exportPs1 = Join-Path $idfPath 'export.ps1'
    if (-not (Test-Path $exportPs1)) {
        throw "[bootstrap] 缺少 $exportPs1"
    }

    Write-Host "[bootstrap] 正在导出 IDF 环境：$exportPs1"
    # export.ps1 内部会调用 python 并把提示写到 stderr；EAP=Stop 下 2>&1 会把
    # NativeCommandError 当成终止错误，所以这一段临时降级为 Continue。
    $prevEap = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $exportLog = . $exportPs1 2>&1
    } finally {
        $ErrorActionPreference = $prevEap
    }
    foreach ($line in $exportLog) { Write-Verbose "$line" }

    if ($env:IDF_PYTHON_ENV_PATH -ne $script:Bootstrap_ExpectedPyEnv) {
        throw "[bootstrap] IDF_PYTHON_ENV_PATH=$($env:IDF_PYTHON_ENV_PATH)，期望 $($script:Bootstrap_ExpectedPyEnv)。多半是 python 3.11 没被排在 PATH 最前。"
    }
    if (-not (Get-Command -Name 'idf.py' -ErrorAction SilentlyContinue)) {
        throw "[bootstrap] export.ps1 执行后 idf.py 仍不可用"
    }
    return $true
}

function Get-IdfPyLauncher {
    <# 返回确定可用的 idf.py 启动方式（python.exe + tools/idf.py），避免函数作用域陷阱 #>
    if (-not $env:IDF_PYTHON_ENV_PATH) { return $null }
    $python = Join-Path $env:IDF_PYTHON_ENV_PATH 'Scripts\python.exe'
    if (-not (Test-Path $python)) { return $null }
    if (-not $env:IDF_PATH) { return $null }
    $idfScript = Join-Path $env:IDF_PATH 'tools\idf.py'
    if (-not (Test-Path $idfScript)) { return $null }
    return [pscustomobject]@{
        Python     = $python
        Script     = $idfScript
        EnvPath    = $env:IDF_PYTHON_ENV_PATH
        IdfPath    = $env:IDF_PATH
        CommandLine = "$python $idfScript"
    }
}

function Get-PowerShellCommandName {
    <# 提示文案用：本机只有 Windows PowerShell 5.1，没有 pwsh 时不要建议 pwsh #>
    if (Get-Command -Name 'pwsh' -ErrorAction SilentlyContinue) { return 'pwsh' }
    return 'powershell'
}

function Get-PowerShellHostExe {
    <# 子进程复用同一 PowerShell 版本（脚本互相调用时用） #>
    if ($PSVersionTable.PSEdition -eq 'Core') {
        $pwsh = Join-Path $PSHOME 'pwsh.exe'
        if (Test-Path $pwsh) { return $pwsh }
    }
    $winps = Join-Path $PSHOME 'powershell.exe'
    if (Test-Path $winps) { return $winps }
    return 'powershell.exe'
}

function Show-IdfEnvironment {
    $launcher = Get-IdfPyLauncher
    Write-Host "[bootstrap] IDF_PATH            = $env:IDF_PATH"
    Write-Host "[bootstrap] IDF_PYTHON_ENV_PATH = $env:IDF_PYTHON_ENV_PATH"
    Write-Host "[bootstrap] IDF_TARGET          = $(if ($env:IDF_TARGET) { $env:IDF_TARGET } else { '(未设置)' })"
    if ($launcher) {
        Write-Host "[bootstrap] idf.py 入口        = $($launcher.Script)"
        Write-Host "[bootstrap] python             = $($launcher.Python)"
    } else {
        Write-Host "[bootstrap] idf.py 入口        = （不可用）"
    }
    $pythonVersion = & (Join-Path $script:Bootstrap_IdfPythonBin 'python.exe') --version 2>&1
    Write-Host "[bootstrap] 引导 python        = $pythonVersion"
}

# ---------------------------------------------------------------------------
# 直接运行（非点源）时：导出 + 打印
# ---------------------------------------------------------------------------
if ($MyInvocation.InvocationName -ne '.') {
    $null = Initialize-EspIdfEnvironment
    if (-not $env:IDF_TARGET) { $env:IDF_TARGET = 'esp32s3' }
    Show-IdfEnvironment
    Write-Host "[bootstrap] 完成。下一步：$(Get-PowerShellCommandName) -NoProfile -File scripts/build.ps1"
}
