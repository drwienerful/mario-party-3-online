# Builds one mod: clang (every src/*.c) -> ld.lld (build/mod.elf) -> RecompModTool (build/<name>.nrm).
# Same steps and flags as the mods' Makefiles, for Windows without make.
# Usage: tools\build_mod.ps1 <mod folder> [-Clean] [-Toml other.toml] [-CFlags '-DNAME=1', ...]
#   -Toml picks another manifest in the mod folder (for test variants with their own id/filename; default mod.toml).
#   -CFlags adds compiler flags, e.g. defines that pick a variant.
# Tool locations can be overridden with the env vars MP3_CLANG_BIN (folder with clang + ld.lld) and RECOMP_MOD_TOOL.
param(
    [Parameter(Mandatory = $true)][string]$ModDir,
    [switch]$Clean,
    [string]$Toml = 'mod.toml',
    [string[]]$CFlags = @()
)
$ErrorActionPreference = 'Stop'

$clangBin = if ($env:MP3_CLANG_BIN) { $env:MP3_CLANG_BIN } else { 'C:\msys64\clang64\bin' }
$modTool  = if ($env:RECOMP_MOD_TOOL) { $env:RECOMP_MOD_TOOL } else { 'D:\Projects\N64Recomp\build\Release\RecompModTool.exe' }
foreach ($p in @("$clangBin\clang.exe", "$clangBin\ld.lld.exe", $modTool)) {
    if (-not (Test-Path $p)) { throw "Missing tool: $p" }
}
$env:PATH = "$clangBin;$env:PATH"   # MSYS2's clang needs its own DLLs on PATH

Push-Location $ModDir
try {
    if ($Clean -and (Test-Path build)) { Remove-Item -Recurse -Force build }
    New-Item -ItemType Directory -Force build | Out-Null

    $cflags = @('-target', 'mips', '-mips2', '-mabi=32', '-O2', '-G0', '-mno-abicalls', '-mno-odd-spreg',
        '-mno-check-zero-division', '-fomit-frame-pointer', '-ffast-math', '-fno-unsafe-math-optimizations',
        '-fno-builtin-memset', '-Wall', '-Wextra', '-Wno-unused-parameter', '-Wno-unsupported-floating-point-opt',
        '-nostdinc', '-ffunction-sections', '-D_LANGUAGE_C', '-I', 'include') + $CFlags
    $objs = @()
    foreach ($src in Get-ChildItem src -Filter *.c) {
        $obj = "build/$($src.BaseName).o"
        & "$clangBin\clang.exe" @cflags -c "src/$($src.Name)" -o $obj
        if ($LASTEXITCODE -ne 0) { throw "clang failed on $($src.Name)" }
        $objs += $obj
    }

    # MSYS2's lld defaults to its MinGW (COFF) driver because its default target is Windows; -m elf32btsmip
    # (big-endian 32-bit MIPS ELF) picks the ELF linker that the Makefile's ld.lld is on Linux.
    & "$clangBin\ld.lld.exe" -m elf32btsmip @objs -nostdlib -T mod.ld -Map build/mod.map --unresolved-symbols=ignore-all `
        --emit-relocs -e 0 --no-nmagic -gc-sections -o build/mod.elf
    if ($LASTEXITCODE -ne 0) { throw 'ld.lld failed' }

    & $modTool $Toml build
    if ($LASTEXITCODE -ne 0) { throw 'RecompModTool failed' }
    $name = (Select-String -Path $Toml -Pattern '^mod_filename\s*=\s*"([^"]+)"').Matches[0].Groups[1].Value
    Write-Host "Built $((Resolve-Path "build/$name.nrm").Path)"
}
finally { Pop-Location }
