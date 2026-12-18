# Independent kernel replay of a module's import closure with the toolchain's leanchecker.
#   .\check_final.ps1 -Module Pure30L631C236 -Exe leanchecker.exe
param([Parameter(Mandatory)][string]$Module, [string]$Exe = 'leanchecker.exe', [string]$Extra = '')
$here = $PSScriptRoot
$s8 = Join-Path (Split-Path $here) 'signed8\trees\formal'
$formal = if ($env:CHECK_FORMAL) { $env:CHECK_FORMAL } else { Join-Path $here 'formal' }
$s8 = if ($env:CHECK_S8) { $env:CHECK_S8 } else { $s8 }
$l = '<repo>\lean'
$bin = "$env:USERPROFILE\.elan\toolchains\leanprover--lean4---v4.37.0-rc1\bin"
$env:LEAN_PATH = (@($formal, $s8, "$l\.lake\build\lib\lean") + @(
    Get-ChildItem -LiteralPath "$l\.lake\packages" -Directory |
        ForEach-Object { "$($_.FullName)\.lake\build\lib\lean" })) -join ';'
$log = Join-Path $here "logs\check_$($Exe -replace '\.exe','')_$Module.log"
$sw = [Diagnostics.Stopwatch]::StartNew()
$args2 = @($Module); if ($Extra) { $args2 = @($Extra) + $args2 }
$p = Start-Process -FilePath "$bin\$Exe" -PassThru -NoNewWindow -ArgumentList $args2 `
    -RedirectStandardOutput $log -RedirectStandardError "$log.err"
$null = $p.Handle
$p.PriorityClass = 'BelowNormal'
$peak = 0
while (-not $p.HasExited) { try { $p.Refresh(); if ($p.PeakWorkingSet64 -gt $peak) { $peak = $p.PeakWorkingSet64 } } catch {}; Start-Sleep -Milliseconds 200 }
$p.WaitForExit()
"{0} exit={1} wall_s={2:F0} cpu_s={3:F0} peak_mb={4:F0}" -f $Module, $p.ExitCode, $sw.Elapsed.TotalSeconds, $p.TotalProcessorTime.TotalSeconds, ($peak/1MB) | Tee-Object -FilePath "$log.summary"
