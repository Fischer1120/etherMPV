$ErrorActionPreference = 'Stop'
$dir = (Resolve-Path 'out/portable').Path
foreach ($relative in @('etherMPV.exe','Qt6Core.dll','Qt6Quick.dll','platforms/qwindows.dll','imageformats/qsvg.dll','shaders/SSimDownscaler.glsl','shaders/ravu_zoom_ar_r3.glsl')) {
    if (!(Test-Path "$dir/$relative")) { throw "Missing $relative" }
}
if (!(Get-ChildItem "$dir/*mpv*.dll")) { throw 'Missing libmpv' }
if (!(Get-ChildItem "$dir/tls/*.dll")) { throw 'Missing Qt TLS backend' }
$previous = $env:PATH
try {
    $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
    $env:QSG_RHI_PREFER_SOFTWARE_RENDERER = '1'
    $env:MPVDESKTOP_BENCH = '6'
    $env:MPVDESKTOP_TEST_DIR = Join-Path $env:RUNNER_TEMP 'player-smoke'
    $env:QT_FORCE_STDERR_LOGGING = '1'
    $log = Join-Path $env:RUNNER_TEMP 'player-stderr.txt'
    $proc = Start-Process "$dir/etherMPV.exe" -WorkingDirectory $dir -PassThru -RedirectStandardError $log
    if (!$proc.WaitForExit(45000)) { $proc.Kill(); throw 'Player did not exit after smoke test' }
    Get-Content $log | Select-Object -Last 28
    if (Select-String -Quiet -Path $log -Pattern 'Failed to create srv|Validation failed:|failed to load component') {
        throw 'Windows texture or QML initialization failed'
    }
    if ($proc.ExitCode -ne 0) { throw "Player exit code $($proc.ExitCode)" }
    if (!(Test-Path "$env:MPVDESKTOP_TEST_DIR/0.png")) { throw 'Qt did not render the player window' }
} finally { $env:PATH = $previous }
