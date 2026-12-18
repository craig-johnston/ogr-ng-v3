# Check numbered Lean chunks one process at a time and record cost per module.
# Gap named: the signed8 replay snippet (REPLAY.md) runs Lean but records no memory or time.
# Same toolchain, LEAN_PATH layout, -j1 -M4096 as REPLAY.md; oleans go to lean9\formal.
#   .\run_chunks.ps1 -Family Pure30L631 -First 0 -Last 19 -Mask 4
param(
    [Parameter(Mandatory)][string]$Family,
    [int]$First = 0, [int]$Last = 0,
    [int]$Mask = 4,                       # logical-CPU affinity mask (4 = CPU 2)
    [string]$Priority = 'BelowNormal',
    [int]$MemMB = 4096,
    [switch]$Normal
)
$ErrorActionPreference = "Stop"
if ($env:LEAN9_MEM) { $MemMB = [int]$env:LEAN9_MEM }
$here = $PSScriptRoot
$formal = Join-Path $here 'formal'
$logs = Join-Path $here 'logs'
$s8 = Join-Path (Split-Path $here) 'signed8\trees\formal'
$l = '<repo>\lean'
$bin = "$env:USERPROFILE\.elan\toolchains\leanprover--lean4---v4.37.0-rc1\bin"
$env:LEAN_NUM_THREADS = '1'
$env:LEAN_PATH = (@($formal, $s8, "$l\.lake\build\lib\lean") + @(
    Get-ChildItem -LiteralPath "$l\.lake\packages" -Directory |
        ForEach-Object { "$($_.FullName)\.lake\build\lib\lean" })) -join ';'
$csv = Join-Path $logs "$Family.costs.csv"
if (-not $env:NOCSV -and -not (Test-Path $csv)) { 'module,src_bytes,exit,wall_s,cpu_s,peak_ws_mb,priority,mask' | Set-Content $csv }
$prio = if ($Normal) { 'Normal' } else { $Priority }
for ($i = $First; $i -le $Last; $i++) {
    $m = "${Family}C$i"
    $src = Join-Path $formal "$m.lean"
    $out = Join-Path $logs "$m.log"
    $err = Join-Path $logs "$m.err"
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $p = Start-Process -FilePath "$bin\lean.exe" -PassThru -NoNewWindow `
        -ArgumentList @('-j1', "-M$MemMB", '-o', "`"$formal\$m.olean`"", "`"$src`"") `
        -RedirectStandardOutput $out -RedirectStandardError $err
    $null = $p.Handle
    try { $p.PriorityClass = $prio; if (-not $Normal -and $Mask -ne 0) { $p.ProcessorAffinity = [IntPtr]$Mask } } catch {}
    $peak = 0
    while (-not $p.HasExited) {
        try { $p.Refresh(); if ($p.PeakWorkingSet64 -gt $peak) { $peak = $p.PeakWorkingSet64 } } catch {}
        Start-Sleep -Milliseconds 100
    }
    $p.WaitForExit()
    $sw.Stop()
    $cpu = try { $p.TotalProcessorTime.TotalSeconds } catch { [double]::NaN }
    $row = '{0},{1},{2},{3:F1},{4:F1},{5:F0},{6},{7}' -f $m, (Get-Item $src).Length, $p.ExitCode,
        $sw.Elapsed.TotalSeconds, $cpu, ($peak / 1MB), $prio, $(if ($Normal -or $Mask -eq 0) { 'all' } else { $Mask })
    if (-not $env:NOCSV) { Add-Content $csv $row }
    Set-Content (Join-Path $logs "$m.cost") $row
    Write-Output $row
    if ($p.ExitCode -ne 0) { Write-Output "FAILED $m"; exit 1 }
}
