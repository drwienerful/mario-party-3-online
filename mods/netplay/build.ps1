# Builds build\mp3_netplay.nrm (the mod) and build\mp3_netplay.dll (its native library, ..\..\native\mp3_netplay).
# Install: copy both files into %LOCALAPPDATA%\MarioParty3Recompiled\mods (the DLL must sit next to the .nrm).
param([switch]$Clean)
$ErrorActionPreference = 'Stop'
& "$PSScriptRoot\..\..\tools\build_mod.ps1" -ModDir $PSScriptRoot -Clean:$Clean
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$clangBin = if ($env:MP3_CLANG_BIN) { $env:MP3_CLANG_BIN } else { 'C:\msys64\clang64\bin' }
$env:PATH = "$clangBin;$env:PATH"
$src = "$PSScriptRoot\..\..\native\mp3_netplay\netplay.c"
$out = "$PSScriptRoot\build\mp3_netplay.dll"
# -static: no MSYS2 DLLs needed at run time (only Windows' own).
& "$clangBin\clang.exe" -O2 -Wall -Wextra -shared -static -o $out $src -lws2_32 -luser32 -lgdi32 -lbcrypt -lwinhttp -lcomctl32 -luxtheme
if ($LASTEXITCODE -ne 0) { throw 'clang failed on the DLL' }
Write-Host "Built $((Resolve-Path $out).Path)"
