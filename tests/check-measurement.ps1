$ErrorActionPreference = 'Stop'
$log = [IO.Path]::GetTempFileName()
function New-PlaybackSample([int]$Time, [int]$Drop) {
    'sample {0} "gpu-next" "d3d11va" dropped "{1}" dec-drop "{1}" avsync "-0.001"' -f $Time,$Drop
}
try {
    @(
        foreach ($i in 2..5) { New-PlaybackSample $i 12 }
        'display on'
        foreach ($i in 6..9) { New-PlaybackSample $i 13 }
        'display dim'
        foreach ($i in 10..13) { New-PlaybackSample $i 90 }
        'display on'
        foreach ($i in 14..17) { New-PlaybackSample $i (80 + $i) }
        'display off'
        foreach ($i in 18..24) { New-PlaybackSample $i 400 }
    ) | Set-Content -LiteralPath $log
    $result = @(& "$PSScriptRoot/measure-playback.ps1" -Log $log)
    if ($result.Count -ne 2 -or $result[0].StartSec -ne 6 -or $result[0].SubsequentDrops -ne 0 -or
        $result[1].EndSec -ne 17 -or $result[1].SubsequentDrops -ne 3 -or $result[1].DecodeDrops -ne 3 -or
        $result[1].PeakAbsSyncMs -ne 1) { throw 'Invalid screen-on intervals' }
    @(
        'display on'
        foreach ($i in 2..5) { New-PlaybackSample $i 0 }
        'progress 5.25 "gpu-next"'
        foreach ($i in 6..9) { New-PlaybackSample $i 30 }
    ) | Set-Content -LiteralPath $log
    $result = @(& "$PSScriptRoot/measure-playback.ps1" -Log $log)
    if ($result.Count -ne 2 -or $result[1].BaselineDrops -ne 30 -or $result[1].SubsequentDrops -ne 0) {
        throw 'Counted hidden-window drops as visible playback'
    }
    'display off' | Set-Content -LiteralPath $log
    $rejected = $false
    try { & "$PSScriptRoot/measure-playback.ps1" -Log $log }
    catch { $rejected = $_.Exception.Message -like 'Insufficient continuous*' }
    if (!$rejected) { throw 'Accepted unconfirmed playback' }
    'Screen-on measurement checks passed'
} finally { Remove-Item -LiteralPath $log }
