# compile a module of lean9\formal that imports only core/Mathlib (same LEAN_PATH as compile1.ps1) and report time/memory
param([Parameter(Mandatory)][string]$Module,[int]$MaxMB=12000,[int]$LeanM=12000)
& "$PSScriptRoot\compile1.ps1" -Module $Module -MaxMB $MaxMB -LeanM $LeanM
