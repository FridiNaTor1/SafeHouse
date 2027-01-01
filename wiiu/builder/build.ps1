# Builds the player's program: one small .exe that runs on every Windows 10 and 11 without anything installed.
# -Compiler: the folder of the C# compiler (dotnet.exe and sdk\...\Roslyn\bincore\csc.dll).
param([Parameter(Mandatory)][string]$Data, [Parameter(Mandatory)][string]$Out, [Parameter(Mandatory)][string]$Compiler, [string]$Icon)
$fw = "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319"; $csc = Get-ChildItem "$Compiler\sdk\*\Roslyn\bincore\csc.dll" | Select-Object -Last 1 -ExpandProperty FullName
$refs = 'mscorlib','System','System.Core','System.Drawing','System.Windows.Forms','System.IO.Compression' | % { "/r:$fw\$_.dll" }
if ($Icon) { $refs += "/win32icon:$Icon" }
& "$Compiler\dotnet.exe" $csc /nologo /noconfig /nostdlib /target:winexe /platform:x64 /optimize+ /langversion:7.3 /utf8output /deterministic "/pathmap:$PSScriptRoot=." `
  $refs "/resource:$Data,data.zip" "/resource:$PSScriptRoot\texts.txt,texts.txt" "/out:$Out" (Get-ChildItem $PSScriptRoot -Filter *.cs | % FullName)
if ($LASTEXITCODE) { exit 1 }; "$Out $((Get-Item $Out).Length) bytes"
