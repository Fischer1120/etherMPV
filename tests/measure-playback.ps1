param([Parameter(Mandatory)] [string] $Log)
$ErrorActionPreference = 'Stop'
# A change of display state, a pause or a seek breaks the cumulative counter baseline.
$on = $false
$segment = 0
$position = -1
$points = @(foreach ($line in Get-Content -LiteralPath $Log) {
    if ($line -match '^display (on|dim|off)\s*$') {
        $on = $Matches[1] -eq 'on'
        $segment++
        continue
    }
    if ($line -match '^progress ') { $segment++; continue }
    if (!$on) { continue }
    if ($line -match '^sample ([\d.]+) "(gpu(?:-next)?|sw)" "([^"]+)" dropped "(\d+)" dec-drop "(\d+)" avsync "([-\d.]*)"') {
        $time = [double]$Matches[1]
        if ($time -lt $position -or $time -gt $position + 2.5) { $segment++ }
        $position = $time
        if ($time -lt 2) { continue }
        [pscustomobject]@{
            Segment = $segment
            Position = $time
            Renderer = $Matches[2]
            Decoder = $Matches[3]
            Dropped = [int]$Matches[4]
            DecodeDrops = [int]$Matches[5]
            SyncMs = if ($Matches[6]) { [Math]::Abs([double]$Matches[6]) * 1000 }
        }
    }
})
$intervals = @(foreach ($group in ($points | Group-Object Segment)) {
    $samples = $group.Group
    $first = $samples[0]
    $last = $samples[-1]
    if ($samples.Count -lt 3 -or ($last.Position - $first.Position) -lt 2) { continue }
    $sync = @($samples | Where-Object { $null -ne $_.SyncMs })
    [pscustomobject]@{
        Renderer = $last.Renderer
        Decoder = $last.Decoder
        StartSec = $first.Position
        EndSec = $last.Position
        BaselineDrops = $first.Dropped
        SubsequentDrops = $last.Dropped - $first.Dropped
        DecodeDrops = $last.DecodeDrops - $first.DecodeDrops
        PeakAbsSyncMs = if ($sync.Count) { ($sync | Measure-Object SyncMs -Maximum).Maximum }
        Log = $Log
    }
})
if (!$intervals.Count) { throw "Insufficient continuous screen-on playback. See $Log" }
$intervals
