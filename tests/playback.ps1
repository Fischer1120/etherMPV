param(
    [Parameter(Mandatory)] [string] $PlayerPath,
    [Parameter(Mandatory)] [string] $Media,
    [ValidateRange(0,3)] [int] $Preset = 0,
    [ValidateRange(10,7200)] [int] $Seconds = 27
)
$ErrorActionPreference = 'Stop'
$exe = (Resolve-Path -LiteralPath $PlayerPath).Path
$source = (Resolve-Path -LiteralPath $Media).Path
$log = Join-Path ([IO.Path]::GetTempPath()) ("etherMPV-" + [guid]::NewGuid() + ".log")
$keys = 'MPVDESKTOP_BENCH','MPVDESKTOP_PRESET','MPVDESKTOP_TEST_DIR','QT_FORCE_STDERR_LOGGING','QSG_INFO'
$old = @{}
foreach ($key in $keys) { $old[$key] = [Environment]::GetEnvironmentVariable($key) }
try {
    $env:MPVDESKTOP_BENCH = "$Seconds"
    $env:MPVDESKTOP_PRESET = "$Preset"
    $env:MPVDESKTOP_TEST_DIR = $null
    $env:QT_FORCE_STDERR_LOGGING = '1'
    $env:QSG_INFO = '1'
    $process = Start-Process -FilePath $exe -ArgumentList ('"' + $source + '"') -WorkingDirectory (Split-Path $exe) -RedirectStandardError $log -PassThru
    if (!$process.WaitForExit(($Seconds + 15) * 1000)) {
        $process.Kill()
        throw "Player timed out. See $log"
    }
    if ($process.ExitCode -ne 0) { throw "Exit code $($process.ExitCode). See $log" }
} finally {
    foreach ($key in $keys) { [Environment]::SetEnvironmentVariable($key, $old[$key]) }
}
& "$PSScriptRoot/measure-playback.ps1" -Log $log | Select-Object @{n='File';e={Split-Path $source -Leaf}},@{n='Preset';e={$Preset}},*
