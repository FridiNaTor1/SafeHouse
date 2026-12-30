# Windows x64, C++20. All four decoder headers are next to the translation unit.
[CmdletBinding()]
param(
    [string] $Output = (Join-Path $PSScriptRoot '..\..\..\..\motion\SlyMotionReader.exe')
)

$ErrorActionPreference = 'Stop'
if ([string]::IsNullOrWhiteSpace($Output)) { throw 'Specify an output directory or an .exe path.' }
$destination = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Output)
if ((Test-Path -LiteralPath $destination -PathType Container) -or
    [IO.Path]::GetExtension($destination) -ine '.exe') {
    $destination = Join-Path $destination 'SlyMotionReader.exe'
}
$source = Join-Path $PSScriptRoot 'SlyMotionReader.cpp'
foreach ($name in 'SlyMotionReader.cpp', 'pal_aseg_pose.h', 'pal_aseg_tracks.h', 'pal_angle_axis.h', 'pal_class_2f_nodes.h') {
    if (!(Test-Path -LiteralPath (Join-Path $PSScriptRoot $name) -PathType Leaf)) {
        throw "Missing MotionReader source file $name."
    }
}
$vswhere = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
if (!(Test-Path -LiteralPath $vswhere -PathType Leaf)) { throw 'Visual Studio Installer is required.' }
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if ($LASTEXITCODE -ne 0 -or !$vs) { throw 'MSVC C++ x64 Build Tools missing.' }
$dev = Join-Path $vs 'Common7\Tools\VsDevCmd.bat'
if (!(Test-Path -LiteralPath $dev -PathType Leaf)) { throw 'Visual Studio developer command prompt missing.' }

# Initialise MSVC in a private child process. Do not change the runner's PATH or
# leave object files in the checkout. The compiler finds quoted headers locally.
$parent = [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($destination))
$stage = [IO.Directory]::CreateDirectory((Join-Path $parent.FullName ('.motion-' + [Guid]::NewGuid().ToString('N'))))
$exe = Join-Path $stage.FullName 'SlyMotionReader.exe'
$obj = Join-Path $stage.FullName 'SlyMotionReader.obj'
$process = $null
try {
    $start = [Diagnostics.ProcessStartInfo]::new()
    $start.FileName = $env:ComSpec
    $start.WorkingDirectory = $stage.FullName
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.EnvironmentVariables['MOTION_DEV'] = $dev
    $start.EnvironmentVariables['MOTION_SOURCE'] = $source
    $start.EnvironmentVariables['VSCMD_START_DIR'] = $stage.FullName
    $start.Arguments = '/d /s /c "call "%MOTION_DEV%" -no_logo -arch=x64 -host_arch=x64 && cl.exe /nologo /std:c++20 /utf-8 /EHsc /O2 /fp:precise /MT /W4 "%MOTION_SOURCE%" /FoSlyMotionReader.obj /FeSlyMotionReader.exe /link /Brepro"'
    $process = [Diagnostics.Process]::Start($start)
    $process.WaitForExit()
    if ($process.ExitCode -ne 0 -or !(Test-Path -LiteralPath $exe -PathType Leaf)) {
        throw "SlyMotionReader build failed ($($process.ExitCode))."
    }
    [IO.File]::Copy($exe, $destination, $true)
}
finally {
    if ($process) { $process.Dispose() }
    [IO.File]::Delete($obj)
    [IO.File]::Delete($exe)
    if (![IO.Directory]::GetFileSystemEntries($stage.FullName).Length) { $stage.Delete() }
}
Get-Item -LiteralPath $destination
