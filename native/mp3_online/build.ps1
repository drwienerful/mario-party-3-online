# Builds build\Mario Party 3 Online.exe: the launcher (launcher.c) with the netplay mod packed inside it.
# The netplay mod is built first (mods\netplay\build.ps1), so the packed copy is always the newest.
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path "$PSScriptRoot\..\..").Path
& "$repo\mods\netplay\build.ps1"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
$clangBin = if ($env:MP3_CLANG_BIN) { $env:MP3_CLANG_BIN } else { 'C:\msys64\clang64\bin' }
$env:PATH = "$clangBin;$env:PATH"
$pack = "$PSScriptRoot\build\pack"
New-Item -ItemType Directory -Force $pack | Out-Null
Copy-Item "$repo\mods\netplay\build\mp3_netplay.nrm", "$repo\mods\netplay\build\mp3_netplay.dll", "$repo\mods\netplay\noise.txt" $pack
Push-Location $PSScriptRoot
try {
    & "$clangBin\windres.exe" launcher.rc -O coff -o build/launcher.res.o
    if ($LASTEXITCODE -ne 0) { throw 'windres failed' }
} finally { Pop-Location }
$out = "$PSScriptRoot\build\Mario Party 3 Online.exe"
# -static: no MSYS2 DLLs needed at run time (only Windows' own).
& "$clangBin\clang.exe" -O2 -Wall -Wextra -municode -mwindows -static -o $out "$PSScriptRoot\launcher.c" `
    "$PSScriptRoot\build\launcher.res.o" -lcomdlg32 -lshell32 -luser32 -lgdi32 -lcomctl32 -luxtheme -lwinhttp -lws2_32 -lbcrypt
if ($LASTEXITCODE -ne 0) { throw 'clang failed on the launcher' }
Write-Host "Built $((Resolve-Path $out).Path)"
