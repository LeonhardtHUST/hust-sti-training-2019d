param(
    [string]$Port = '',
    [int]$Fmin = 1000,
    [int]$Fmax = 100000,
    [int]$Points = 61,
    [int]$SettleMs = 10,
    [switch]$Waveform,
    [switch]$Resistance,
    [switch]$Diagnose,
    [string]$OutDir = ''
)

# 2019D 自动采集：通过 Windows COM 口（STM32 USB CDC，VID 0483 PID 5740）
# 发 W/S/C/R/O/F/A 命令，把原始应答、扫频点、800 点波形写成 capture.json。
# 本脚本只负责“采”，分析交给同目录的 analyze.py。

$ErrorActionPreference = 'Stop'

function Find-2019dPort {
    # 先按 VID/PID 找候选，再只保留当前真正存在的 COM 口；
    # PnP 里可能残留已拔掉的设备（Status=Unknown），不能直接拿来打开。
    $active = @([System.IO.Ports.SerialPort]::GetPortNames())
    $candidates = @()
    $devices = Get-PnpDevice -Class Ports -ErrorAction SilentlyContinue |
        Where-Object { $_.InstanceId -like '*VID_0483&PID_5740*' }
    foreach ($device in $devices) {
        if ($device.FriendlyName -match '(COM\d+)') {
            $candidates += $Matches[1]
        }
    }
    foreach ($candidate in $candidates) {
        if ($active -contains $candidate) { return $candidate }
    }
    throw ("找不到可用的 2019D USB CDC（VID_0483&PID_5740）。" +
        "当前活动串口：$($active -join ', ')。请用 -Port COMx 指定，或检查 USB 线/驱动。")
}

if ([string]::IsNullOrWhiteSpace($Port)) {
    $Port = Find-2019dPort
}

if ([string]::IsNullOrWhiteSpace($OutDir)) {
    $stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $OutDir = Join-Path $env:TEMP "2019d-sweep-$stamp"
}
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

$serial = New-Object System.IO.Ports.SerialPort($Port, 115200, 'None', 8, 'One')
$serial.NewLine = "`n"
$serial.ReadTimeout = 600
$serial.WriteTimeout = 800
$serial.DtrEnable = $true
$serial.RtsEnable = $true

$rawLines = New-Object System.Collections.Generic.List[string]

function Read-Line {
    try {
        $line = $serial.ReadLine().Trim()
        if ($line.Length -eq 0) { return $null }
        $rawLines.Add($line)
        return $line
    } catch [System.TimeoutException] {
        return $null
    }
}

function Read-Until {
    param(
        [string]$Pattern,
        [int]$TimeoutSec
    )
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $deadline) {
        $line = Read-Line
        if ($null -eq $line) { continue }
        if ($line -match $Pattern) { return $line }
    }
    return $null
}

function Send-Command {
    param(
        [string]$Command,
        [string]$AckPattern = '^@(OK|ERR)',
        [int]$TimeoutSec = 3
    )
    $serial.WriteLine($Command)
    return Read-Until -Pattern $AckPattern -TimeoutSec $TimeoutSec
}

function Parse-Status {
    param([string]$Line)
    $result = [ordered]@{}
    if ($Line -notmatch '^@STATUS\s+(.*)$') { return $null }
    foreach ($token in ($Matches[1] -split ',')) {
        $pair = $token -split '=', 2
        if ($pair.Count -eq 2) {
            $result[$pair[0].Trim()] = $pair[1].Trim()
        }
    }
    return $result
}

$statuses = New-Object System.Collections.Generic.List[object]
$sweepPoints = New-Object System.Collections.Generic.List[object]
$waveformSamples = New-Object System.Collections.Generic.List[object]
$fault = $null
$captureError = $null

try {
    $serial.Open()
    Start-Sleep -Milliseconds 200

    # 先查一次状态，确认固件在线、当前是否 BUSY/ERROR。
    $statusLine = Send-Command -Command '?' -AckPattern '^@STATUS'
    if ($statusLine) {
        $status = Parse-Status $statusLine
        if ($status) { $statuses.Add($status) }
    }

    $versionLine = Send-Command -Command 'V' -AckPattern '^@VERSION'
    $firmwareVersion = 'unknown'
    if ($versionLine -match '^@VERSION\s+(.*)$') {
        $firmwareVersion = $Matches[1].Trim()
    }

    # 上一次测量可能停在 REPORT/ERROR；先 A 清掉，避免 S 返回 BUSY。
    if ($statusLine -and ($statusLine -notmatch 'state=IDLE')) {
        $abort = Send-Command -Command 'A'
        Start-Sleep -Milliseconds 150
        $statusLine = Send-Command -Command '?' -AckPattern '^@STATUS'
        if ($statusLine) {
            $status = Parse-Status $statusLine
            if ($status) { $statuses.Add($status) }
        }
    }

    # 设置扫频参数；W 只影响下一次 S。
    $ack = Send-Command -Command "W $Fmin $Fmax $Points $SettleMs"
    if ($ack -notmatch '^@OK') {
        throw "W 命令失败：$ack"
    }
    Start-Sleep -Milliseconds 100

    # 单次扫频。固件的 S 会先回 @OK S，再发 CSV，最后发 REPORT/ERROR 状态。
    $ack = Send-Command -Command 'S'
    if ($ack -notmatch '^@OK') {
        throw "S 命令失败：$ack"
    }
    $endLine = Read-Until -Pattern '^@STATUS state=(REPORT|ERROR)' -TimeoutSec 25
    if (-not $endLine) {
        throw '等待扫频 REPORT/ERROR 超时'
    }
    $endStatus = Parse-Status $endLine
    if ($endStatus) { $statuses.Add($endStatus) }
    Start-Sleep -Milliseconds 150

    foreach ($line in $rawLines) {
        if ($line -match '^(\d+),(\d+),(\d+),(-?\d+(?:\.\d+)?),(-?\d+(?:\.\d+)?)$') {
            $sweepPoints.Add([ordered]@{
                freqHz       = [int]$Matches[1]
                inputVppMv   = [int]$Matches[2]
                outputVppMv  = [int]$Matches[3]
                gainDb       = [double]$Matches[4]
                phaseDeg     = [double]$Matches[5]
            })
        }
    }

    # C 采 800 点。C 本身不打开 DDS；先发 K 保持 CH0 1 kHz 满量程。
    # 旧固件不认识 K（返回 @ERR CMD），此时退回原行为，由 analyze.py 标记全 0。
    if ($Waveform) {
        $holdAck = Send-Command -Command 'K 1000 1023'
        if ($holdAck -match '^@OK') {
            Start-Sleep -Milliseconds 200
        }
        $ack = Send-Command -Command 'C'
        if ($ack -notmatch '^@OK') {
            $captureError = "C 命令失败：$ack"
        } else {
            $deadline = (Get-Date).AddSeconds(5)
            while (($waveformSamples.Count -lt 800) -and ((Get-Date) -lt $deadline)) {
                $line = Read-Line
                if ($null -eq $line) { continue }
                if ($line -match '^(\d+),(\d+)$') {
                    $waveformSamples.Add([ordered]@{
                        ch1 = [int]$Matches[1]
                        ch2 = [int]$Matches[2]
                    })
                }
            }
            if ($waveformSamples.Count -ne 800) {
                $captureError = "波形点数不是 800（实际 $($waveformSamples.Count)）"
            }
        }
        if ($holdAck -match '^@OK') {
            $null = Send-Command -Command 'A'
        }
    }

    # R/O 单独测；失败时固件会回 @STATUS ERROR 或 @ERR，保留原始状态。
    if ($Resistance) {
        foreach ($command in @('R', 'O')) {
            $ack = Send-Command -Command $command
            if ($ack -notmatch '^@OK') {
                $captureError = "$command 命令失败：$ack"
                continue
            }
            $line = Read-Until -Pattern '^@STATUS state=(REPORT|ERROR)' -TimeoutSec 10
            if ($line) {
                $status = Parse-Status $line
                if ($status) { $statuses.Add($status) }
            } else {
                $captureError = "$command 等待 REPORT/ERROR 超时"
            }
            Start-Sleep -Milliseconds 100
        }
    }

    # F 诊断：RIN → ROUT → 快扫；失败时可能停在 RIN/ROUT，不产生 @FAULT。
    if ($Diagnose) {
        $ack = Send-Command -Command 'F'
        if ($ack -notmatch '^@OK') {
            $captureError = "F 命令失败：$ack"
        } else {
            $deadline = (Get-Date).AddSeconds(20)
            while ((Get-Date) -lt $deadline) {
                $line = Read-Line
                if ($null -eq $line) { continue }
                if ($line -match '^@FAULT\s+(.*)$') {
                    $fault = [ordered]@{ raw = $line }
                    foreach ($token in ($Matches[1] -split ',')) {
                        $pair = $token -split '=', 2
                        if ($pair.Count -eq 2) {
                            $fault[$pair[0].Trim()] = $pair[1].Trim()
                        }
                    }
                    break
                }
                if ($line -match '^@STATUS state=(REPORT|ERROR)') {
                    $status = Parse-Status $line
                    if ($status) { $statuses.Add($status) }
                    if ($line -match 'state=ERROR') { break }
                }
                if ($line -match '^@ERR') { break }
            }
        }
    }
} catch {
    $captureError = $_.Exception.Message
} finally {
    if ($serial.IsOpen) { $serial.Close() }
    $serial.Dispose()
}

$lastStatus = $null
if ($statuses.Count -gt 0) { $lastStatus = $statuses[$statuses.Count - 1] }

$capture = [ordered]@{
    capturedAt   = (Get-Date).ToUniversalTime().ToString('o')
    port         = $Port
    firmwareVersion = $firmwareVersion
    fmin         = $Fmin
    fmax         = $Fmax
    points       = $Points
    settleMs     = $SettleMs
    waveform     = $Waveform.IsPresent
    resistance   = $Resistance.IsPresent
    diagnose     = $Diagnose.IsPresent
    error        = $captureError
    lastStatus   = $lastStatus
    statuses     = $statuses
    sweep        = $sweepPoints
    waveformData = $waveformSamples
    fault        = $fault
}

$capturePath = Join-Path $OutDir 'capture.json'
$rawPath = Join-Path $OutDir 'raw.log'
$capture | ConvertTo-Json -Depth 10 | Set-Content -Path $capturePath -Encoding UTF8
$rawLines | Set-Content -Path $rawPath -Encoding UTF8

Write-Output "PORT=$Port"
Write-Output "OUTDIR=$OutDir"
Write-Output "CAPTURE=$capturePath"
Write-Output "POINTS=$($sweepPoints.Count)"
Write-Output "WAVEFORM=$($waveformSamples.Count)"
if ($captureError) { Write-Output "ERROR=$captureError" }
if ($lastStatus) {
    Write-Output ("STATUS=state={0},mode={1},points={2},target={3},err={4},rin={5},rout={6}" -f `
        $lastStatus['state'], $lastStatus['mode'], $lastStatus['points'], `
        $lastStatus['target'], $lastStatus['err'], $lastStatus['rin_ohm'], $lastStatus['rout_ohm'])
}
