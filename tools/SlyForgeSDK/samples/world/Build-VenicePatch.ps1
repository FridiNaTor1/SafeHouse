param(
    [Parameter(Mandatory)][string]$Runtime,
    [Parameter(Mandatory)][string]$PalData
)

$ErrorActionPreference = 'Stop'
$runtimePath = (Resolve-Path -LiteralPath $Runtime).Path
$dataPath = (Resolve-Path -LiteralPath $PalData).Path
if (!(Test-Path -LiteralPath (Join-Path $dataPath 'extraction_manifest.json') -PathType Leaf)) {
    throw 'Select the extracted SafeHouse PAL installation folder.'
}
$scratch = [IO.Directory]::CreateTempSubdirectory('slyforge-venice-').FullName
$source = Join-Path $scratch 'valid.splice'
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'valid.splice') -Destination $source
$profile = Join-Path $scratch 'profile'
$mods = Join-Path $scratch 'empty-mods'
$project = Join-Path $scratch 'venice'
$archive = Join-Path $scratch 'venice-bouncer.zip'
New-Item -ItemType Directory -Path $profile, $mods | Out-Null
$argsBase = @(
    '--data-dir', $dataPath, '--user-dir', $profile, '--mods', $mods, '--no-mod-packages',
    '--editor', '3', '--editor-project', $project, '--editor-hidden', '--editor-size', '800x600'
)

function Invoke-Editor([string]$commands, [string]$logName) {
    $log = & $runtimePath @argsBase '--editor-do' $commands 2>&1
    $log | Set-Content -LiteralPath (Join-Path $scratch "$logName.log")
    if ($LASTEXITCODE -ne 0) { throw "SafeHouse editor failed. See $scratch." }
    return ($log -join "`n")
}

if ($scratch.Contains(';')) { throw 'The Windows temporary folder must not contain a semicolon.' }
Push-Location (Split-Path -Parent $runtimePath)
try {
    $probe = Invoke-Editor "scriptcheck:$source;selectnear:0,0,0;selprint;quit" 'probe'
    if ($probe -notmatch 'disc: Europe' -or $probe -notmatch 'editor: script check ok \(0 oid problems\)' -or
        $probe -notmatch 'editor: sel Bouncer .* 30844 \| 0\.00 0\.00 0\.00') {
        throw "The installation does not match the verified PAL Venice sample. See $scratch."
    }
    Invoke-Editor "selectnear:0,0,0;move:125,0,0;save;zip:$archive;quit" 'edit' | Out-Null
    $reopened = Invoke-Editor 'selectnear:125,0,0;selprint;quit' 'reopen'
    if (!(Test-Path -LiteralPath $archive) -or $reopened -notmatch 'editor: sel Bouncer .* 30844 \| 125\.00 0\.00 0\.00') {
        throw "The saved change or native ZIP could not be verified. See $scratch."
    }
    "PASS · Splice syntax and PAL Venice patch · $archive"
} finally {
    Pop-Location
}
