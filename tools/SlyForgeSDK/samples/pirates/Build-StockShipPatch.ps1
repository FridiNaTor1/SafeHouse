param(
    [Parameter(Mandatory)][string]$Runtime,
    [Parameter(Mandatory)][string]$PalData,
    [string]$RuntimeDllDir,
    [ValidateRange(15, 600)][int]$TimeoutSeconds = 120
)

$ErrorActionPreference = 'Stop'
$runtimePath = (Resolve-Path -LiteralPath $Runtime).Path
$dataPath = (Resolve-Path -LiteralPath $PalData).Path
$manifest = Get-Content -Raw -LiteralPath (Join-Path $dataPath 'extraction_manifest.json') | ConvertFrom-Json
if ($manifest.game -ne 'sly3' -or $manifest.region -ne 'Europe' -or $manifest.disc -notmatch 'SCES-53409') {
    throw 'Select the extracted SafeHouse PAL Sly 3 installation (SCES-53409).'
}
$world = @($manifest.worlds | Where-Object { $_.record -eq 32 -and $_.code -eq 'p_at_sea' })
if ($world.Count -ne 1) { throw 'This extraction has no verified Pirates sea world at record 32.' }
$worldIndex = Get-Content -Raw -LiteralPath (Join-Path $dataPath 'Worlds/p_at_sea/p_at_sea.world.json') | ConvertFrom-Json
$design = Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot 'stock-ship.json') | ConvertFrom-Json
$stockOid = [int]$design.shipOid
if ($stockOid -ne 44989) { throw 'This recipe is verified for stock ship 44989 only.' }
$movement = @([int]$design.positionDelta.x, [int]$design.positionDelta.y, [int]$design.positionDelta.z)
if ($movement | Where-Object { [Math]::Abs([long]$_) -gt 100000 }) {
    throw 'Each position change must be between -100000 and 100000 native units.'
}
$portMaxHp = [int]$design.maximumHealth.port
$starboardMaxHp = [int]$design.maximumHealth.starboard
if ($portMaxHp -notin 1..1000 -or $starboardMaxHp -notin 1..1000) {
    throw 'Maximum health must be between 1 and 1000 for each side.'
}
$shipParts = @($worldIndex.parts | Where-Object { $_.objects | Where-Object { $_.oid -eq $stockOid -and $_.cid -eq 88 } })
$expectedPart = 'World/061 p_boat_galleon_medium/Objects.bin'
if ($shipParts.Count -ne 1 -or $shipParts[0].file -ne $expectedPart) {
    throw 'The verified stock SHIP record is unavailable.'
}
$partPath = "Worlds/p_at_sea/$expectedPart"
$partFile = Join-Path $dataPath $partPath
$sourceHash = (Get-FileHash -LiteralPath $partFile -Algorithm SHA256).Hash

$scratch = [IO.Directory]::CreateTempSubdirectory('slyforge-pirates-').FullName
if ($scratch.Contains(';')) { throw 'SafeHouse editor commands require a temporary folder without semicolons.' }
$profile = Join-Path $scratch 'profile'
$mods = Join-Path $scratch 'empty-mods'
$project = Join-Path $scratch 'pirates-stock-ship'
$archive = Join-Path $scratch 'pirates-stock-ship.sly3mod'
New-Item -ItemType Directory -Path $profile, $mods | Out-Null
$argsBase = @(
    '--data-dir', $dataPath, '--user-dir', $profile, '--mods', $mods, '--no-mod-packages',
    '--editor', '32', '--editor-project', $project, '--editor-hidden', '--editor-size', '800x600'
)

function Invoke-Editor([string]$Commands, [string]$LogName) {
    $startInfo = [Diagnostics.ProcessStartInfo]::new($runtimePath)
    $startInfo.WorkingDirectory = Split-Path -Parent $runtimePath
    $startInfo.CreateNoWindow = $true
    $startInfo.UseShellExecute = $false
    $startInfo.RedirectStandardOutput = $true
    $startInfo.RedirectStandardError = $true
    foreach ($arg in ($argsBase + '--editor-do' + $Commands)) { $startInfo.ArgumentList.Add($arg) }
    if ($RuntimeDllDir) {
        $dllPath = (Resolve-Path -LiteralPath $RuntimeDllDir).Path
        $startInfo.Environment['PATH'] = $dllPath + [IO.Path]::PathSeparator + $env:PATH
    }
    $process = [Diagnostics.Process]::Start($startInfo)
    try {
        $stdout = $process.StandardOutput.ReadToEndAsync()
        $stderr = $process.StandardError.ReadToEndAsync()
        $finished = $process.WaitForExit($TimeoutSeconds * 1000)
        if (!$finished) { $process.Kill($true); $process.WaitForExit() }
        $log = $stdout.GetAwaiter().GetResult() + "`n" + $stderr.GetAwaiter().GetResult()
        $log | Set-Content -LiteralPath (Join-Path $scratch "$LogName.log")
        if (!$finished) { throw "SafeHouse timed out. See $scratch for the native editor log." }
        if ($process.ExitCode -ne 0) { throw "SafeHouse editor failed ($($process.ExitCode)). See $scratch." }
        return $log
    } finally { $process.Dispose() }
}

function Read-ShipState([string]$Log) {
    $pose = [regex]::Match($Log, "(?m)^editor: sel [^\r\n]*\b$stockOid\s*\|\s*([-0-9.]+)\s+([-0-9.]+)\s+([-0-9.]+)")
    $hp = [regex]::Match($Log, '(?m)^editor: option 1968 \(list\) kind 18 bytes (0500[0-9A-F]{8}0500[0-9A-F]{8})\r?$')
    if (!$pose.Success -or !$hp.Success) { throw "The editor did not report the template position and max health. See $scratch." }
    $hpBytes = [Convert]::FromHexString($hp.Groups[1].Value)
    return [pscustomobject]@{
        Position = @(1..3 | ForEach-Object {
            [double]::Parse($pose.Groups[$_].Value, [Globalization.CultureInfo]::InvariantCulture)
        })
        PortMaxHp = [BitConverter]::ToInt32($hpBytes, 2)
        StarboardMaxHp = [BitConverter]::ToInt32($hpBytes, 8)
    }
}

$delta = $movement -join ','
$build = Invoke-Editor "select:$stockOid;selprint;opts;move:$delta;listset:1968:0=$portMaxHp;listset:1968:1=$starboardMaxHp;save;zip:$archive;quit" 'build'
if ($build -notmatch 'disc: Europe') { throw "The runtime did not open PAL. See $scratch." }
$original = Read-ShipState $build
$reopened = Read-ShipState (Invoke-Editor "select:$stockOid;selprint;opts;quit" 'reopen')
for ($axis = 0; $axis -lt 3; $axis++) {
    if ([Math]::Abs($reopened.Position[$axis] - $original.Position[$axis] - $movement[$axis]) -gt 0.02) {
        throw "The saved stock ship position could not be verified. See $scratch."
    }
}
if ($reopened.PortMaxHp -ne $portMaxHp -or $reopened.StarboardMaxHp -ne $starboardMaxHp) {
    throw "The saved port or starboard max health could not be verified. See $scratch."
}
if ((Get-FileHash -LiteralPath $partFile -Algorithm SHA256).Hash -ne $sourceHash) {
    throw "The original object file changed. See $scratch."
}
$zip = [IO.Compression.ZipFile]::OpenRead($archive)
try {
    $modEntry = $zip.GetEntry('mod.json')
    if (!$zip.GetEntry("files/$partPath") -or !$modEntry) {
        throw "The exported mod is missing the expected native object patch. See $scratch."
    }
    $reader = [IO.StreamReader]::new($modEntry.Open())
    try { $package = $reader.ReadToEnd() | ConvertFrom-Json }
    finally { $reader.Dispose() }
    $matchingWorld = @($package.worlds | Where-Object { $_.record -eq 32 -and $_.fnv64 -eq $worldIndex.fnv64 })
    if ($package.format -ne 'safehouse-mod' -or $package.game -ne 'sly3' -or
        $package.regions -notcontains 'Europe' -or $matchingWorld.Count -ne 1) {
        throw "The package manifest does not match the source world and edition. See $scratch."
    }
} finally { $zip.Dispose() }
"PASS: Pirates stock ship $stockOid moved from ($($original.Position -join ', ')) to ($($reopened.Position -join ', '))."
"Maximum HP (port, starboard): ($($original.PortMaxHp), $($original.StarboardMaxHp)) -> ($($reopened.PortMaxHp), $($reopened.StarboardMaxHp)). Original part unchanged."
"Package: $archive"
