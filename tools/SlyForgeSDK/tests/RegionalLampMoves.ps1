# Run in a fresh pwsh with a matching Studio DLL, an empty dual-edition C++ project
# and two local extraction folders. No export or write access to either game.
param(
    [Parameter(Mandatory)][string]$Studio,
    [Parameter(Mandatory)][string]$Project,
    [Parameter(Mandatory)][string]$Pal,
    [Parameter(Mandatory)][string]$Usa,
    [string]$PalEdit,
    [string]$UsaEdit
)
$ErrorActionPreference='Stop'
$asm=[Reflection.Assembly]::LoadFrom((Resolve-Path -LiteralPath $Studio).Path)
$archiveType=$asm.GetType('SlySdk.Native.ProjectArchive',$true)
$replay=$asm.GetType('SlySdk.Native.GuestRegionalReplay',$true)
$worldType=$asm.GetType('SlySdk.Native.SafeHouseInstallations+World',$true)
$gameType=$asm.GetType('SlySdk.Native.SafeHouseInstallations+Installation',$true)
$call=$replay.GetMethod('TryReplay',[Reflection.BindingFlags]'Static,NonPublic')
$world=[Activator]::CreateInstance($worldType,[object[]]@(3,'v_ext'))
$worlds=[Array]::CreateInstance($worldType,1)
$worlds[0]=$world
function Read-LampData($root,$edition,$id,$group,$indexHash,$editorSave) {
    $root=(Resolve-Path -LiteralPath $root).Path
    $manifest=Join-Path $root 'extraction_manifest.json'
    $game=$gameType.GetConstructors()[0].Invoke([object[]]@([string]$manifest,[string]$root,[string]$edition,$null,$worlds,$null))
    $key="Worlds/v_ext/World/$id v_ext/Objects.bin"
    $original=[IO.File]::ReadAllBytes((Join-Path $root $key))
    $index='Worlds/v_ext/v_ext.world.json'
    $meta=@{format='safehouse-mod';format_version=1;game='sly3';files_format=3;regions=@($edition)
        worlds=@(@{record=3;path=$index;fnv64=$indexHash});dependencies=@()}
    $doc=[Text.Json.JsonDocument]::Parse([IO.File]::ReadAllText((Join-Path $root $index)))
    try {
        $positions=@(foreach($part in $doc.RootElement.GetProperty('parts').EnumerateArray()) {
            if ($part.GetProperty('kind').GetString() -ne 'objects' -or $part.GetProperty('group').GetInt32() -ne $id) {continue}
            foreach ($record in $part.GetProperty('objects').EnumerateArray()) {
                if ($record.GetProperty('cid').GetInt32() -ne 8) {continue}
                $offset=$record.GetProperty('offset').GetInt32()
                if ([BitConverter]::ToInt32($original,$offset+13) -eq $group -and $original[$offset+17] -eq 255) {
                    $offset + 56
                }
            }
        })
    } finally {$doc.Dispose()}
    if ($positions.Count -ne 18) {throw "Expected 18 placements in $edition, got $($positions.Count)"}
    $actual=$null
    if ($editorSave) {
        $zip=[IO.Compression.ZipFile]::OpenRead((Resolve-Path -LiteralPath $editorSave).Path)
        try {
            $entry=$zip.GetEntry("files/$key")
            if ($entry.Length -ne $original.Length) {throw 'Expected same-size Map Editor translation'}
            $actual=[byte[]]::new($original.Length)
            $stream=$entry.Open()
            try {$stream.ReadExactly($actual,0,$actual.Length)} finally {$stream.Dispose()}
        } finally {$zip.Dispose()}
    }
    $folder="editor/native-worlds/$edition/003/"
    return @{game=$game;original=$original;actual=$actual;at=$positions;root=$folder;path=$folder+"files/$key"
        metadata=[Text.Encoding]::UTF8.GetBytes(($meta|ConvertTo-Json -Compress -Depth 6))}
}
$eu=Read-LampData $Pal 'Europe' 329 155707 'cd379d81af131f1d' $PalEdit
$us=Read-LampData $Usa 'USA' 328 155699 'a2b967885d436dc2' $UsaEdit
foreach ($source in @($eu,$us)) {
    $target=if ($source -eq $eu) {$us} else {$eu}
    $archive=$archiveType::Load((Resolve-Path -LiteralPath $Project).Path)
    $archive.Entries.Add($source.root+'mod.json',$source.metadata)
    $attempts=@('unchanged','rotation','trailing','nonfinite','truncated','all')
    if ($source.actual -and $target.actual) {$attempts+='native'}
    foreach ($case in $attempts) {
        $bytes=$source.original.Clone()
        $expected=$target.original.Clone()
        $index=0
        foreach ($at in $source.at) {
            $axis=$index%3*4
            $value=[single]([BitConverter]::ToSingle($bytes,$at+$axis)+32+$index)
            [BitConverter]::GetBytes($value).CopyTo($bytes,$at+$axis)
            [BitConverter]::GetBytes($value).CopyTo($expected,$target.at[$index]+$axis)
            $index++
        }
        switch ($case) {
            unchanged {$bytes=$source.original}
            rotation {$bytes[$source.at[0]-1]=$bytes[$source.at[0]-1] -bxor 1}
            trailing {$bytes[-1]=$bytes[-1] -bxor 1}
            nonfinite {[BitConverter]::GetBytes([single]::NaN).CopyTo($bytes,$source.at[0])}
            truncated {[Array]::Resize([ref]$bytes, $bytes.Length-1)}
            native {$bytes=$source.actual;$expected=$target.actual}
        }
        $archive.Entries[$source.path]=$bytes
        $count=$archive.Entries.Count
        $before=[Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($bytes))
        $params=[object[]]@($archive,$source.game,$world,$target.game,'')
        $ok=$call.Invoke($null,$params)
        if ($ok -ne ($case -in @('all','native'))) {throw "$case expected a different result, got $ok ($($params[4]))"}
        if ($before -ne [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($archive.Entries[$source.path]))) {throw 'Source changed'}
        if ($ok) {
            $result=$archive.Entries[$target.path]
            if (!$result -or [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($result)) -ne
                [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($expected))) {throw 'Incorrect regional result'}
            if ($call.Invoke($null,$params) -or $params[4] -ne 'occupied') {throw 'Expected occupied refusal'}
            [void]$archive.Entries.Remove($target.path)
            [void]$archive.Entries.Remove($target.root+'mod.json')
        }
        if ($archive.Entries.Count -ne $count) {throw 'Unexpected project mutation'}
        "PASS $($source.game.Region) $case"
    }
}
