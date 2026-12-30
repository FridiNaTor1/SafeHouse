param(
    [Parameter(Mandatory = $true)]
    [string] $Recomp,
    [string] $SafeHouse = (Join-Path $PSScriptRoot '../../..'),
    [string] $Output = (Join-Path $env:LOCALAPPDATA 'SlyModTools/PAL Catalog')
)
$ErrorActionPreference = 'Stop'
$Recomp = (Resolve-Path -LiteralPath $Recomp).Path
$SafeHouse = (Resolve-Path -LiteralPath $SafeHouse).Path
$catalogTool = Join-Path (Split-Path $PSScriptRoot) 'verification/pal-catalog-tool'
New-Item -ItemType Directory -Force -Path $catalogTool, $Output | Out-Null
$Output = (Resolve-Path -LiteralPath $Output).Path
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'MSVC C++ Build Tools ontbreekt.' }
$dev = Join-Path $vs 'Common7/Tools/VsDevCmd.bat'
$batch = Join-Path $catalogTool 'build.cmd'
$exe = Join-Path $catalogTool 'pal-s3-model-export.exe'
$toolSource = Join-Path $Recomp 'native/pal_sly_skin_preview.cpp'
@"
@echo off
call "$dev" -arch=x64 -host_arch=x64 >nul
if errorlevel 1 exit /b 1
cd /d "$catalogTool"
cl /nologo /std:c++20 /EHsc /O2 /I"$Recomp\native" /I"$SafeHouse\Libraries\include" "$toolSource" /Fe:"$exe"
"@ | Set-Content -LiteralPath $batch -Encoding ascii
& $batch
if ($LASTEXITCODE -ne 0) { throw 'PAL-modeldecoder kon niet worden gebouwd.' }
$fixtures = @(
    @{ name='Bentley'; source='097-bentley.bin'; mode='--bentley'; target='sly3:pal:i_trainer:97:25'; file='bentley.gltf'; clip=535 },
    @{ name='Murray'; source='176-murray.bin'; mode='--murray'; target='sly3:pal:i_trainer:176:26'; file='murray.gltf' },
    @{ name='Doberman Guard'; source='050-doberman_guard.bin'; mode='--doberman'; target='sly3:pal:i_trainer:50:19900'; file='doberman.gltf' }
)
$catalogTool = (Resolve-Path -LiteralPath $catalogTool).Path
$stage = Join-Path $catalogTool ('stage-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $stage | Out-Null
try {
    $catalog = foreach ($asset in $fixtures) {
        $source = Join-Path $Recomp ('assets/level-resources/i_trainer/' + $asset.source)
        if (!(Test-Path -LiteralPath $source -PathType Leaf)) { throw "PAL-resource ontbreekt: $source" }
        $raw = Join-Path $catalogTool $asset.file
        & $exe $source $raw $asset.mode | Write-Host
        if ($LASTEXITCODE -ne 0) { throw "Export mislukt: $($asset.name)" }
        $convertedSource = $raw
        $kind = 'Skeletal mesh'
        if ($asset.clip) {
            $convertedSource = Join-Path $catalogTool ('bentley-aseg' + $asset.clip + '.gltf')
            & python -B (Join-Path $Recomp 'Export-PalBentleyWalkPose.py') --source $raw --output $convertedSource --clip $asset.clip | Write-Host
            if ($LASTEXITCODE -ne 0) { throw "PAL-animatie-export mislukt: $($asset.name)" }
            $kind = "Skeletal mesh · PAL ASEG $($asset.clip)"
        }
        & python -B (Join-Path $Recomp 'Convert-PalSlyPreviewAxes.py') $convertedSource (Join-Path $stage $asset.file) --pal-units-are-centimeters
        if ($LASTEXITCODE -ne 0) { throw "Assenconversie mislukt: $($asset.name)" }
        [ordered]@{ name=$asset.name; file=$asset.file; target=$asset.target; kind=$kind; world='i_trainer' }
    }
    $catalog | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $stage 'catalog.json') -Encoding utf8
    & python -B (Join-Path $PSScriptRoot 'Attach-LocalPalPreviewTextures.py') --catalog $stage --output $Output --recomp $Recomp --doberman-decoder $exe
    if ($LASTEXITCODE -ne 0) { throw 'PAL-catalogus kon niet worden gevalideerd en gepubliceerd.' }
}
finally {
    $stagePath = (Resolve-Path -LiteralPath $stage).Path
    if ($stagePath.StartsWith($catalogTool + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
        Remove-Item -LiteralPath $stagePath -Recurse
    }
}
Get-Item -LiteralPath (Join-Path $Output 'catalog.json')
