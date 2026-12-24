# Run in a new PowerShell process. Use a trusted stage or an explicitly approved local library with all three samples.
[CmdletBinding(DefaultParameterSetName='Data')]
param(
    [Parameter(Mandatory)] [string] $Runtime,
    [Parameter(Mandatory, ParameterSetName='Data')] [string] $DataDirectory,
    [Parameter(Mandatory, ParameterSetName='Disc')] [string] $Disc,
    [Parameter(Mandatory)] [string] $Stage,
    [Parameter(Mandatory)] [ValidateSet('Hud','Jetpack','Coupe','World','Library','LibraryFlight')] [string] $Mode,
    [string] $EvidenceRoot = [IO.Path]::GetTempPath()
)
$ErrorActionPreference = 'Stop'
$runtimePath = (Resolve-Path -LiteralPath $Runtime).ProviderPath
$package = (Resolve-Path -LiteralPath $Stage).ProviderPath
$folder = [IO.Directory]::CreateDirectory((Join-Path $EvidenceRoot ('sly-test-' + [guid]::NewGuid().ToString('N')))).FullName
$profilePath = Join-Path $folder 'Profile'
$modsDir = [IO.Directory]::CreateDirectory((Join-Path $profilePath 'Mods')).FullName
$image = Join-Path $folder 'screenshot.png'
$log = Join-Path $folder 'game.log'
Write-Output "Evidence $folder"
$source = if ($PSCmdlet.ParameterSetName -eq 'Data') {
    if (!(Test-Path -LiteralPath (Join-Path $DataDirectory 'extraction_manifest.json'))) { throw 'Need converted Sly 3 data.' }
    @('--data-dir', (Resolve-Path -LiteralPath $DataDirectory).ProviderPath)
} else {
    @('--disc', (Resolve-Path -LiteralPath $Disc).ProviderPath)
}
$options = $source + @('--user-dir', $profilePath, '--mods', $modsDir, '--no-mod-packages', '--mod-test-world',
    '--headless', '--fixed-dt', '--renderer', 'opengl', '--size', '1280x720', '--screenshot', $image)
$before = (Get-FileHash -LiteralPath $runtimePath).Hash
$start = [Diagnostics.ProcessStartInfo]::new()
$start.FileName = $runtimePath
$start.WorkingDirectory = $folder
$start.UseShellExecute = $false
$start.CreateNoWindow = $true
$start.RedirectStandardOutput = $true
$start.RedirectStandardError = $true
foreach ($key in @('SLY3_RUNTIME_TEST_MODULE', 'SLY3_RUNTIME_TEST_BEHAVIOR', 'SLY3_RUNTIME_TEST_WORLD_READ', 'SLY2_MODS', 'SLY3_MOD_PACKAGE')) {
    [void]$start.Environment.Remove($key)
}
$start.Environment['SDL_AUDIODRIVER'] = 'dummy'
if ($Mode -in 'Library','LibraryFlight') {
    $options += @('--guest-library', $package)
    $expected = @('guest initialized, world 4, HUD [1-9]\d* bytes','Jetpack equipped on L1',
                  'coupe guest initialized','jetpack guest initialized')
    if ($Mode -eq 'LibraryFlight') {
        $start.Environment['SLY2N_GADGETPRINT'] = '1'
        $options += @('--frames','110','--press','L1@66+43')
        $expected += @('jetpack: start', 'jetpack: stop', 'jetpack: [1-9]\d* behavior frame responses')
    } else {
        $start.Environment['SLY2N_RENDERALL'] = '1'
        $options += @('--frames','810','--press',
            'L3@460+3,R3@460+3,CROSS@470+2,LX=255@515+39,LY=201@515+24,TRIANGLE@571+2,CROSS@700+98')
        $expected += @('vehicle spawn: .* parked','vehicle spawn: entered','coupe: [1-9]\d* behavior frame responses')
    }
} elseif ($Mode -in 'Hud','World') {
    $start.Environment['SLY3_RUNTIME_TEST_MODULE'] = $package
    if ($Mode -eq 'World') { $start.Environment['SLY3_RUNTIME_TEST_WORLD_READ'] = '1' }
    $options += @('--frames', '60')
    $expected = @('guest initialized, world 4, HUD [1-9]\d* bytes')
} else {
    $start.Environment['SLY3_RUNTIME_TEST_BEHAVIOR'] = $package
    $options += @('--mod-package', (Join-Path $package 'Overlay'))
    $expected = @('[1-9]\d* behavior frame responses')
    if ($Mode -eq 'Jetpack') {
        $start.Environment['SLY2N_GADGETPRINT'] = '1'
        $options += @('--frames','110','--press','L1@66+43')
        $expected += @('jetpack: start', 'jetpack: stop')
    } else {
        # The source world is read in the background. Draw every frame to allow time for streaming.
        $start.Environment['SLY2N_RENDERALL'] = '1'
        $options += @('--vehicle-spawn-playtest', '--frames', '810', '--press',
            'L3@460+3,R3@460+3,CROSS@470+2,LX=255@515+39,LY=201@515+24,TRIANGLE@571+2,CROSS@700+98')
        $expected += @('vehicle spawn: .* parked', 'vehicle spawn: entered')
    }
}
foreach ($option in $options) { $start.ArgumentList.Add($option) }
$process = [Diagnostics.Process]::Start($start)
try {
    $stdout = $process.StandardOutput.ReadToEndAsync()
    $stderr = $process.StandardError.ReadToEndAsync()
    if (!$process.WaitForExit(180000)) {
        $process.Kill($true)
        throw "Timed out after three minutes. See $folder"
    }
    $text = $stdout.GetAwaiter().GetResult() + [Environment]::NewLine + $stderr.GetAwaiter().GetResult()
    [IO.File]::WriteAllText($log, $text)
    if ($process.ExitCode -ne 0) { throw "Game exited with $($process.ExitCode). See $log" }
    if ($text -match 'quarantined|guest rejected|guest shutdown failed') { throw "Guest failed. See $log" }
    foreach ($pattern in ($expected + @('guest stopped, HUD 0 bytes'))) {
        if ($text -notmatch $pattern) { throw "Missing $pattern in $log" }
    }
    if (!(Test-Path -LiteralPath $image)) { throw "Missing screenshot in $folder" }
    if ((Get-FileHash -LiteralPath $runtimePath).Hash -ne $before) { throw 'Runtime hash changed.' }
    Write-Output "$Mode checks passed. Runtime SHA256 $before"
    Write-Output "Review $image"
} finally {
    $process.Dispose()
}
