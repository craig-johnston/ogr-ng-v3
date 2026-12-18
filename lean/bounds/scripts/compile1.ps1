# Compile one module from lean9\formal (any name) with the shared LEAN_PATH. Kills Lean if its working set exceeds -MaxMB.
param([Parameter(Mandatory)][string]$Module,[int]$MaxMB=6000,[int]$LeanM=4096)
$here=$PSScriptRoot;$s8=Join-Path (Split-Path $here) 'signed8\trees\formal';$l='<repo>\lean'
$bin="$env:USERPROFILE\.elan\toolchains\leanprover--lean4---v4.37.0-rc1\bin"
$env:LEAN_NUM_THREADS='1'
$env:LEAN_PATH=(@("$here\formal",$s8,"$l\.lake\build\lib\lean")+@(Get-ChildItem "$l\.lake\packages" -Directory|%{"$($_.FullName)\.lake\build\lib\lean"})) -join ';'
$out="$here\logs\compile1_$Module.out"
$sw=[Diagnostics.Stopwatch]::StartNew()
$p=Start-Process "$bin\lean.exe" -PassThru -NoNewWindow -ArgumentList @("-j1","-M$LeanM",'-o',"`"$here\formal\$Module.olean`"","`"$here\formal\$Module.lean`"") -RedirectStandardOutput $out -RedirectStandardError "$out.err"
$null=$p.Handle;$p.PriorityClass='BelowNormal'
$peak=0;$killed=$false
while(-not $p.HasExited){try{$p.Refresh();$m=$p.WorkingSet64/1MB;if($m -gt $peak){$peak=$m};if($m -gt $MaxMB){$p.Kill();$killed=$true}}catch{};Start-Sleep -Milliseconds 300}
$p.WaitForExit()
Get-Content $out,"$out.err" -ErrorAction SilentlyContinue | Out-String -Width 4000
"exit=$($p.ExitCode) wall_s=$([int]$sw.Elapsed.TotalSeconds) cpu_s=$([int]$p.TotalProcessorTime.TotalSeconds) peak_mb=$([int]$peak) killed=$killed"
