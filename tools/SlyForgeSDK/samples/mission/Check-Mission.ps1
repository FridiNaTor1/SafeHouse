$ErrorActionPreference = 'Stop'
$directory = (Resolve-Path -LiteralPath $PSScriptRoot).Path
$module = Get-ChildItem (Join-Path $env:USERPROFILE '.nuget/packages/moonsharp/2.0.0/lib') -Recurse -Filter MoonSharp.Interpreter.dll |
    Where-Object FullName -Match 'netstandard' |
    Select-Object -First 1
if (!$module) { throw 'Restore the native SDK solution to install its MoonSharp dependency.' }
Add-Type -Path $module.FullName

$lua = [MoonSharp.Interpreter.Script]::new()
$preloadFile = Join-Path $directory 'scripts/Preload.lua'
$missionFile = Join-Path $directory 'scripts/Mission.lua'
$preload = $lua.Call($lua.LoadString([IO.File]::ReadAllText($preloadFile), $null, 'Preload.lua')).Table
$files = $lua.Call($preload.Get('on_preload')).Table
foreach ($file in $files.Values) {
    if (!(Test-Path -LiteralPath (Join-Path $directory $file.String) -PathType Leaf)) {
        throw "Preload file '$($file.String)' does not exist."
    }
}
$mission = $lua.Call($lua.LoadString([IO.File]::ReadAllText($missionFile), $null, 'Mission.lua')).Table
$json = Get-Content -LiteralPath (Join-Path $directory 'data/Mission.json') -Raw | ConvertFrom-Json
$definition = [MoonSharp.Interpreter.Table]::new($lua)
$objectives = [MoonSharp.Interpreter.Table]::new($lua)
foreach ($objective in $json.objectives) { $objectives.Append([MoonSharp.Interpreter.DynValue]::NewString($objective)) }
$definition.Set('objectives', [MoonSharp.Interpreter.DynValue]::NewTable($objectives))
$state = $lua.Call($mission.Get('on_start'), [MoonSharp.Interpreter.DynValue]::NewTable($definition))
$event = [MoonSharp.Interpreter.Table]::new($lua)
$event.Set('kind', [MoonSharp.Interpreter.DynValue]::NewString('reach'))
$callback = $mission.Get('on_event')
$eventValue = [MoonSharp.Interpreter.DynValue]::NewTable($event)

$event.Set('target', [MoonSharp.Interpreter.DynValue]::NewString('inspect_lantern'))
if (($lua.Call($callback, $state, $eventValue)).Boolean) { throw 'The second objective ran out of order.' }
foreach ($objective in $json.objectives) {
    $event.Set('target', [MoonSharp.Interpreter.DynValue]::NewString($objective))
    if (!($lua.Call($callback, $state, $eventValue)).Boolean) { throw "Objective '$objective' did not complete." }
}
if (!$state.Table.Get('complete').Boolean -or ($lua.Call($callback, $state, $eventValue)).Boolean) {
    throw 'The completed mission accepted an extra event.'
}
'PASS · Lua syntax, preload paths and mission objective sequence'
