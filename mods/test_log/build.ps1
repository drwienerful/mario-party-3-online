# Builds build\mp3_test_log.nrm (the mod) and build\mp3_test_log.dll (its native library, ..\..\native\mp3_test_log).
# Testing aid: tools/testrun.py puts both into its own test copies of the game; they are not for the real install.
param([switch]$Clean)
$ErrorActionPreference = 'Stop'
& "$PSScriptRoot\..\..\tools\build_mod.ps1" -ModDir $PSScriptRoot -Clean:$Clean
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$clangBin = if ($env:MP3_CLANG_BIN) { $env:MP3_CLANG_BIN } else { 'C:\msys64\clang64\bin' }
$env:PATH = "$clangBin;$env:PATH"
$src = "$PSScriptRoot\..\..\native\mp3_test_log\test_log.c"
$out = "$PSScriptRoot\build\mp3_test_log.dll"
& "$clangBin\clang.exe" -O2 -Wall -Wextra -shared -static -o $out $src
if ($LASTEXITCODE -ne 0) { throw 'clang failed on the DLL' }
Write-Host "Built $((Resolve-Path $out).Path)"
