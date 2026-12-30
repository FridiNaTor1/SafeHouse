[CmdletBinding(DefaultParameterSetName='Stage')]
param(
    [Parameter(Mandatory, ParameterSetName='Runtime')][string]$Runtime,
    [Parameter(Mandatory, ParameterSetName='Stage')][string]$Stage
)
$ErrorActionPreference='Stop'
if ($env:GITHUB_ACTIONS -ne 'true' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted') {
    throw 'Use the hosted full preview workflow.'
}
if ($PSCmdlet.ParameterSetName -eq 'Runtime') {
    $trust=Get-AuthenticodeSignature -LiteralPath $Runtime
    if ($trust.Status -ne 'Valid' -or $trust.SignerCertificate.Subject -notmatch '(^|, )O=Microsoft Corporation(,|$)') {
        throw 'Microsoft Desktop Runtime publisher or signature did not match.'
    }
    return
}

$assembly=[Reflection.Assembly]::Load([IO.File]::ReadAllBytes((Join-Path $Stage 'SlySdk.dll')))
function Read-EmbeddedList([string]$Resource) {
    $stream=$assembly.GetManifestResourceStream($Resource)
    if (!$stream) {throw "Missing $Resource"}
    $reader=[IO.StreamReader]::new($stream)
    try { $reader.ReadToEnd() -split '\r?\n' | Where-Object { $_ } }
    finally { $reader.Dispose() }
}

$hosts=@(Read-EmbeddedList 'SlyForge.Runtime.inputs')
if ($hosts.Count -ne 2) {throw 'Expected two embedded runtime fingerprints.'}
foreach ($kind in 'WorldEditor','GuestRuntime') {
    $path=Join-Path $Stage "$kind/Sly3-Release.exe"
    if ($hosts -notcontains "$kind $((Get-FileHash -LiteralPath $path).Hash)") {
        throw "Wrong embedded host hash for $kind"
    }
    foreach ($dll in Get-Content -LiteralPath (Join-Path $Stage "$kind/playtest-dependencies.txt")) {
        if ($dll -notmatch '^[A-Za-z0-9._+-]+\.dll$' -or !(Test-Path -LiteralPath (Join-Path $Stage "$kind/$dll") -PathType Leaf)) {
            throw "Missing $kind dependency."
        }
    }
}

$kit=Join-Path $Stage 'GuestSDK'
$seen=@{}
foreach ($item in Read-EmbeddedList 'SlyForge.Guest.inputs') {
    if ($item -notmatch '^([0-9A-Fa-f]{64}) ((?:include|starter)[\\/].+|sly-validate\.exe)$') {
        throw 'Invalid embedded SDK input.'
    }
    $expected=$Matches[1]
    $relative=$Matches[2].Replace('\','/')
    if ($relative.Contains('..') -or $relative.Contains(':') -or $seen.ContainsKey($relative)) {
        throw 'Unsafe or repeated SDK input.'
    }
    if ((Get-FileHash -LiteralPath (Join-Path $kit $relative)).Hash -ne $expected) {
        throw "Wrong embedded SDK hash for $relative"
    }
    $seen[$relative]=$true
}
$files=@(Get-ChildItem -LiteralPath (Join-Path $kit 'include'),(Join-Path $kit 'starter') -Recurse -File)
if ($seen.Count -ne ($files.Count+1) -or !$seen.ContainsKey('sly-validate.exe')) {
    throw 'Incomplete SDK fingerprint set.'
}
Write-Output "Verified both host roles and $($seen.Count) SDK input hashes."
