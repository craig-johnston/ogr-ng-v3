# Usage: gpup.ps1 <out.txt> <exe> <manifests comma list> <quotas comma list> <pools comma list> <reps> [extra args string]
# Guarded parameter sweep of one GPU panel runner (same guard as gpu3.ps1). Each combination runs `reps` times, combinations rotate per repetition.
param([string]$Out, [string]$Exe, [string]$Mans, [string]$Quotas, [string]$Pools, [int]$Reps, [string]$Extra = '')
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$cache = (Resolve-Path (Join-Path $here '..\..\v32\cache_v31')).Path
$log = Join-Path $here 'gpuruns.log'
function Guard($tag) {
  Start-Sleep -Seconds 3
  $apps = ((& nvidia-smi) | Select-String -Pattern '^\|\s+\d+\s+N/A\s+N/A\s+\d+\s+C\s+' | % { $_.Line.Trim() }) -join ';'
  $u = @(); 1..3 | % { $u += [int]((& nvidia-smi --query-gpu=utilization.gpu --format=csv,noheader,nounits).Trim()); Start-Sleep -Milliseconds 300 }
  $s = (Get-Counter '\Processor(_Total)\% Processor Time' -SampleInterval 1 -MaxSamples 2).CounterSamples
  $cpu = ($s | Measure-Object CookedValue -Average).Average
  $bad = @(Get-Process -ErrorAction SilentlyContinue | ? { $_.Name -match '^(ogr_|dnetc|prover|lab32|ph0|bench_|stub_queue|nvcc|cl|link|nasm)' } | % { $_.Name })
  $umax = ($u | Measure-Object -Maximum).Maximum
  $line = "{0} {1} gpu_util_max={2}% cpu_total={3:N1}% procs=[{4}] compute_apps=[{5}]" -f (Get-Date -Format s), $tag, $umax, $cpu, ($bad -join ','), $apps
  if ($apps.Length -gt 0 -or $umax -gt 40 -or $cpu -gt 25 -or $bad.Count -gt 0) { Add-Content $log ("REFUSED " + $line); return $null }
  return $line
}
$combos = @(); foreach ($q in $Quotas.Split(',')) { foreach ($p in $Pools.Split(',')) { $combos += ,@([int]$q, [int]$p) } }
$mm = $Mans.Split(',')
for ($r = 0; $r -lt $Reps; $r++) {
  foreach ($man in $mm) {
    for ($i = 0; $i -lt $combos.Count; $i++) {
      $c = $combos[($i + $r) % $combos.Count]
      $g = $null; for ($try = 0; $try -lt 6 -and -not $g; $try++) { if ($try) { Start-Sleep -Seconds 15 }; $g = Guard "sweep rep=$r manifest=$man quota=$($c[0]) pool=$($c[1]) try=$try" }
      if (-not $g) { Add-Content $Out "REFUSED rep=$r manifest=$man quota=$($c[0]) pool=$($c[1])"; throw "machine busy" }
      Add-Content $log $g
      $args2 = @((Join-Path $here $man), '--quota', $c[0], '--pool', $c[1], '--reps', 1, '--label', 'sw', '--cache', $cache) + @($Extra.Split(' ') | ? { $_ })
      $o = & (Join-Path $here $Exe) @args2 2>&1
      $res = (($o | ? { $_ -like 'RESULT*' }) -join ' ') + ' ' + (($o | ? { $_ -like '*TRACE*' }) -join ' ') + ' split_add=' + $env:OGR_SPLIT_ADD + ' ht=' + $env:OGR_HOST_THREADS + ' grp=' + $env:OGR_DEV_GROUP
      Add-Content $Out ("rep=$r manifest=$man quota=$($c[0]) pool=$($c[1]) " + $res)
    }
  }
}
