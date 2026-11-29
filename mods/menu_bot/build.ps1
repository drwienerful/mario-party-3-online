# Builds build\mp3_menu_bot.nrm (testing aid; the script is src/script.h).
param([switch]$Clean)
& "$PSScriptRoot\..\..\tools\build_mod.ps1" -ModDir $PSScriptRoot -Clean:$Clean
exit $LASTEXITCODE
