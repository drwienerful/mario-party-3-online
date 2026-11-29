# Builds build\mp3_menu_bot.nrm (testing aid; the scripts are in src/script.h, -Script N picks one).
param([switch]$Clean, [int]$Script = 1)
& "$PSScriptRoot\..\..\tools\build_mod.ps1" -ModDir $PSScriptRoot -Clean:$Clean -CFlags "-DMB_SCRIPT=$Script"
exit $LASTEXITCODE
