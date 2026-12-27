param(
    [Parameter(Mandatory)] [string] $PlayerPath,
    [Parameter(Mandatory)] [string] $Media,
    [ValidateRange(0,3)] [int] $Preset = 0,
    [ValidateRange(10,7200)] [int] $Seconds = 27,
    [ValidateRange(0,86400)] [int] $StartSec = 0,
    [string] $Comments,
    [switch] $Fullscreen,
    [switch] $SecondaryScreen
)
$ErrorActionPreference = 'Stop'
$exe = (Resolve-Path -LiteralPath $PlayerPath).Path
if ($Media -match '^https?://') {
    $uri = [uri]$Media
    if (!$uri.IsAbsoluteUri -or !$uri.Host -or $uri.UserInfo -or
        ($uri.Scheme -ne 'https' -and !$uri.IsLoopback)) {
        throw 'Use HTTPS or a local HTTP test server without embedded credentials.'
    }
    $source = $uri.AbsoluteUri
    $label = $uri.Host
} else {
    $source = (Resolve-Path -LiteralPath $Media).Path
    $label = Split-Path $source -Leaf
}
$arguments = @('"' + $source + '"')
if ($Comments) {
    $xml = (Resolve-Path -LiteralPath $Comments).Path
    if ([IO.Path]::GetExtension($xml) -ne '.xml') { throw 'Expected a local XML comment file.' }
    $arguments += '"' + $xml + '"'
}
$log = Join-Path ([IO.Path]::GetTempPath()) ("etherMPV-" + [guid]::NewGuid() + ".log")
$keys = 'MPVDESKTOP_BENCH','MPVDESKTOP_BENCH_START','MPVDESKTOP_BENCH_FULLSCREEN','MPVDESKTOP_BENCH_SCREEN',
        'MPVDESKTOP_PRESET','MPVDESKTOP_TEST_DIR','QT_FORCE_STDERR_LOGGING','QSG_INFO'
$old = @{}
foreach ($key in $keys) { $old[$key] = [Environment]::GetEnvironmentVariable($key) }
try {
    $env:MPVDESKTOP_BENCH = "$Seconds"
    $env:MPVDESKTOP_BENCH_START = "$StartSec"
    $env:MPVDESKTOP_BENCH_FULLSCREEN = [int]$Fullscreen.IsPresent
    if ($SecondaryScreen) { $env:MPVDESKTOP_BENCH_SCREEN = 'secondary' }
    $env:MPVDESKTOP_PRESET = "$Preset"
    $env:MPVDESKTOP_TEST_DIR = $null
    $env:QT_FORCE_STDERR_LOGGING = '1'
    $env:QSG_INFO = '1'
    $process = Start-Process -FilePath $exe -ArgumentList $arguments -WorkingDirectory (Split-Path $exe) -RedirectStandardError $log -PassThru
    if (!$process.WaitForExit(($Seconds + 15) * 1000)) {
        $process.Kill()
        throw "Player timed out. See $log"
    }
    if ($process.ExitCode -ne 0) { throw "Exit code $($process.ExitCode). See $log" }
} finally {
    foreach ($key in $keys) { [Environment]::SetEnvironmentVariable($key, $old[$key]) }
}
& "$PSScriptRoot/measure-playback.ps1" -Log $log | Select-Object @{n='File';e={$label}},@{n='Preset';e={$Preset}},*
