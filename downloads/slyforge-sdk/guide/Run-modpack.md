# Play a downloaded sample with the bundled runtime

For an editable copy, download the `.slyn` linked in the [Jetpack](../samples/jetpack/README.md) or [Canal Coupe](../samples/canal-coupe/README.md) guide and open it in SlyForge. Follow the steps below when you want to test the exact downloaded `.sly3mod` with the runtime from SlyForge Setup.

1. Install SlyForge and put the PAL or USA modpack for your edition in Downloads.
2. Locate your extracted game folder. It contains `extraction_manifest.json`. Copy its path into `$game` below.
3. In PowerShell, set `$pack` to the file you downloaded. Use `$vehicle = $true` for Canal Coupe or `$false` for Jetpack. Run the block to open Test World with that mod active.

```powershell
$game = 'C:\path\to\extracted\sly3-pal'
$pack = Join-Path $env:USERPROFILE 'Downloads\Canal Coupe - PAL.sly3mod'
$vehicle = $true
$sdk = Join-Path $env:LOCALAPPDATA 'Programs\Sly SDK'

Add-Type -AssemblyName System.IO.Compression.FileSystem
$test = Join-Path $env:TEMP ('slyforge-sample-' + [guid]::NewGuid())
New-Item -ItemType Directory -Path $test | Out-Null
$package = Join-Path $test 'Package'
[IO.Compression.ZipFile]::ExtractToDirectory($pack, $package)
$launch = @('--data-dir', $game, '--user-dir', (Join-Path $test 'Profile'),
    '--mod-test-world', '--mod-package', $package)
if ($vehicle) { $launch += '--vehicle-spawn-playtest' }
& (Join-Path $sdk 'WorldEditor\Sly3-Release.exe') @launch
```

For a portable SlyForge install, set `$sdk` to the folder containing `SlySdk.exe`. Test World uses the separate profile created by this command. Close the game window when you finish.
