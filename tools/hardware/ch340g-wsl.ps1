<#
.SYNOPSIS
    RoboEdge 双 CH340G USB-TTL 设备 WSL2 一键穿透与状态检查脚本。

.DESCRIPTION
    通过解析 `usbipd state` 的 JSON 输出动态发现全部同款 VID:PID（默认 1a86:7523）在线设备，
    避免写死易漂移的 BUSID，同时在 WSL2 侧自动核验 /dev/ttyUSB* 节点与 dialout 读写权限。

.EXAMPLE
    .\ch340g-wsl.ps1 -Action status
    .\ch340g-wsl.ps1 -Action attach
    .\ch340g-wsl.ps1 -Action detach
    .\ch340g-wsl.ps1 -Action auto-attach
    .\ch340g-wsl.ps1 -Action bind   # 仅首次共享设备需管理员权限运行
#>
[CmdletBinding()]
param(
    [ValidateSet('status', 'attach', 'detach', 'auto-attach', 'bind')]
    [string]$Action = 'status',

    [string]$HardwareId = '1a86:7523',

    [string]$Distro = '',

    [string[]]$BusIds = @(),

    [int]$WaitSeconds = 5
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Test-IsAdministrator {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = New-Object Security.Principal.WindowsPrincipal($identity)
    return $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

function Get-UsbIpDevices {
    param([string]$HwId, [string[]]$FilterBusIds)

    if (-not (Get-Command usbipd -ErrorAction SilentlyContinue)) {
        throw "未找到 usbipd 命令，请先在 Windows 安装 usbipd-win。"
    }
    if ($HwId -notmatch '^([0-9a-fA-F]{4}):([0-9a-fA-F]{4})$') {
        throw "HardwareId 格式无效：$HwId（示例：1a86:7523）"
    }
    $pattern = "VID_$($Matches[1].ToUpper())&PID_$($Matches[2].ToUpper())"

    $rawJson = (& usbipd state) -join "`n"
    if ($LASTEXITCODE -ne 0) {
        throw "执行 usbipd state 失败（exit=$LASTEXITCODE）。"
    }
    $state = $rawJson | ConvertFrom-Json
    $matched = @()
    foreach ($dev in $state.Devices) {
        if ([string]::IsNullOrWhiteSpace($dev.BusId)) { continue }
        if ($dev.InstanceId -notmatch $pattern) { continue }
        if ($FilterBusIds.Count -gt 0 -and ($FilterBusIds -notcontains $dev.BusId)) { continue }

        $statusText = if (-not [string]::IsNullOrWhiteSpace($dev.ClientIPAddress)) {
            'Attached'
        } elseif (-not [string]::IsNullOrWhiteSpace($dev.PersistedGuid)) {
            'Shared'
        } else {
            'NotShared'
        }

        $matched += [PSCustomObject]@{
            BusId       = $dev.BusId
            State       = $statusText
            Description = $dev.Description
            Guid        = $dev.PersistedGuid
            InstanceId  = $dev.InstanceId
        }
    }
    return @($matched | Sort-Object BusId)
}

function Invoke-WslBash {
    param([string]$Command)
    $clean = $Command -replace "`r", ""
    $b64 = [Convert]::ToBase64String([Text.UTF8Encoding]::new($false).GetBytes($clean))
    $wslArgs = @()
    if (-not [string]::IsNullOrWhiteSpace($Distro)) {
        $wslArgs += @('-d', $Distro)
    }
    $wslArgs += @('-e', 'bash', '-lc', "echo $b64 | base64 -d | bash")
    $output = & wsl @wslArgs 2>&1
    return [PSCustomObject]@{
        ExitCode = $LASTEXITCODE
        Output   = ($output | Out-String).TrimEnd()
    }
}

function Show-WslSerialStatus {
    Write-Host ""
    Write-Host "=== WSL2 串口节点与权限核查 ===" -ForegroundColor Cyan
    $cmd = @'
echo "当前用户与组: $(id -un) -> $(id -Gn)"
if id -Gn | tr ' ' '\n' | grep -qx dialout; then
  echo "dialout 组状态: OK（已具备串口免 chown 读写资格）"
else
  echo "dialout 组状态: MISSING（请一次性执行: wsl -u root usermod -aG dialout $(id -un) 并重开 WSL 会话）"
fi
shopt -s nullglob
devs=(/dev/ttyUSB*)
if [ ${#devs[@]} -eq 0 ]; then
  echo "WSL 串口设备: 未检测到 /dev/ttyUSB*"
else
  ls -la /dev/ttyUSB*
  for d in "${devs[@]}"; do
    if [ -r "$d" ] && [ -w "$d" ]; then
      echo "  [OK] $d 当前用户可直接读写"
    else
      echo "  [WARN] $d 当前用户无读写权限（若刚加过 dialout 组，请重启 WSL 会话或检查 udev 权限）"
    fi
  done
fi
'@
    $res = Invoke-WslBash -Command ($cmd -replace "`r", "")
    Write-Host $res.Output
}

$devices = @(Get-UsbIpDevices -HwId $HardwareId -FilterBusIds $BusIds)

Write-Host "=== Windows 侧目标 USB 串口设备（$HardwareId）===" -ForegroundColor Cyan
if ($devices.Count -eq 0) {
    Write-Host "未检测到在线的 $HardwareId 设备。请检查 USB 连接或调整 -HardwareId / -BusIds。" -ForegroundColor Yellow
    Show-WslSerialStatus
    exit 0
}
$devices | Format-Table BusId, State, Description -AutoSize

switch ($Action) {
    'status' {
        Show-WslSerialStatus
    }

    'bind' {
        $needBind = @($devices | Where-Object { $_.State -eq 'NotShared' })
        if ($needBind.Count -eq 0) {
            Write-Host "所有目标设备均已 Shared，无需重复 bind。" -ForegroundColor Green
            exit 0
        }
        if (-not (Test-IsAdministrator)) {
            Write-Host "首次 bind 需要管理员权限。请以【管理员身份】打开 PowerShell 并运行：" -ForegroundColor Yellow
            foreach ($d in $needBind) {
                Write-Host "  usbipd bind --busid $($d.BusId)"
            }
            exit 1
        }
        foreach ($d in $needBind) {
            Write-Host "正在共享设备 $($d.BusId) ($($d.Description))..."
            & usbipd bind --busid $d.BusId
            if ($LASTEXITCODE -ne 0) { throw "bind $($d.BusId) 失败" }
        }
        Write-Host "共享完成，后续普通权限即可使用 -Action attach 挂载。" -ForegroundColor Green
    }

    'attach' {
        $unshared = @($devices | Where-Object { $_.State -eq 'NotShared' })
        if ($unshared.Count -gt 0) {
            Write-Host "以下设备尚未共享，无法直接 attach：" -ForegroundColor Red
            $unshared | Format-Table BusId, Description -AutoSize
            Write-Host "请先以管理员身份运行本脚本：.\ch340g-wsl.ps1 -Action bind" -ForegroundColor Yellow
            exit 1
        }

        foreach ($d in $devices) {
            if ($d.State -eq 'Attached') {
                Write-Host "[跳过] $($d.BusId) ($($d.Description)) 已挂载在 WSL2 中。" -ForegroundColor DarkGray
                continue
            }
            Write-Host "[挂载] 正在将 $($d.BusId) ($($d.Description)) 穿透至 WSL2..."
            $attachArgs = @('attach', '--wsl')
            if (-not [string]::IsNullOrWhiteSpace($Distro)) { $attachArgs += $Distro }
            $attachArgs += @('--busid', $d.BusId)
            & usbipd @attachArgs
            if ($LASTEXITCODE -ne 0) {
                throw "挂载 $($d.BusId) 失败（exit=$LASTEXITCODE）。请确认 WSL2 已启动且没有其他 Windows 串口软件占用该 COM 口。"
            }
        }

        # 轮询等待 WSL 内核 ch341 驱动完成设备节点枚举
        $expectedCount = $devices.Count
        $deadline = (Get-Date).AddSeconds($WaitSeconds)
        while ((Get-Date) -lt $deadline) {
            $probe = Invoke-WslBash -Command 'ls -1 /dev/ttyUSB* 2>/dev/null | wc -l'
            if ([int]$probe.Output.Trim() -ge $expectedCount) { break }
            Start-Sleep -Milliseconds 300
        }

        Show-WslSerialStatus

        if ($expectedCount -ge 2) {
            Write-Host ""
            Write-Host "=== 快捷双串口环回验收命令（WSL 终端运行）===" -ForegroundColor Green
            Write-Host "  # 终端 1（先启动接收端）"
            Write-Host "  ~/Code/RoboEdge/build/x86_64/roboedge-sim --mode serial-recv --serial-device /dev/ttyUSB1 --baud 115200 --count 50 --timeout-ms 10000"
            Write-Host "  # 终端 2（启动发送端）"
            Write-Host "  ~/Code/RoboEdge/build/x86_64/roboedge-sim --mode serial-send --serial-device /dev/ttyUSB0 --baud 115200 --count 50 --interval-ms 10"
        }
    }

    'detach' {
        $attached = @($devices | Where-Object { $_.State -eq 'Attached' })
        if ($attached.Count -eq 0) {
            Write-Host "当前没有已挂载到 WSL2 的 $HardwareId 设备。" -ForegroundColor Yellow
            exit 0
        }
        foreach ($d in $attached) {
            Write-Host "[卸载] 正在将 $($d.BusId) ($($d.Description)) 归还至 Windows..."
            & usbipd detach --busid $d.BusId
            if ($LASTEXITCODE -ne 0) {
                Write-Warning "卸载 $($d.BusId) 返回退出码 $LASTEXITCODE"
            }
        }
        Show-WslSerialStatus
    }

    'auto-attach' {
        $unshared = @($devices | Where-Object { $_.State -eq 'NotShared' })
        if ($unshared.Count -gt 0) {
            Write-Host "存在未共享设备，请先以管理员运行：.\ch340g-wsl.ps1 -Action bind" -ForegroundColor Red
            exit 1
        }
        Write-Host "启动双口 auto-attach 守护（拔插 CH340G 将自动重新挂载至 WSL2，按 Ctrl+C 停止）..." -ForegroundColor Green
        $procs = @()
        try {
            foreach ($d in $devices) {
                $argList = @('attach', '--wsl')
                if (-not [string]::IsNullOrWhiteSpace($Distro)) { $argList += $Distro }
                $argList += @('--auto-attach', '--busid', $d.BusId)
                Write-Host "  监听 BUSID=$($d.BusId) ($($d.Description))"
                $procs += Start-Process -FilePath 'usbipd' -ArgumentList $argList -NoNewWindow -PassThru
            }
            while ($true) {
                Start-Sleep -Seconds 1
                if (@($procs | Where-Object { -not $_.HasExited }).Count -eq 0) { break }
            }
        } finally {
            foreach ($p in $procs) {
                if ($null -ne $p -and -not $p.HasExited) {
                    Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
                }
            }
            Write-Host "已停止所有 auto-attach 监听进程。" -ForegroundColor Cyan
        }
    }
}
