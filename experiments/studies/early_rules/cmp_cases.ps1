# CPU v3.2 vs GPU v3.2 (exe name as argument, default v32) on every cases_n<order>.txt: per stub nodes, found and digest must be identical.
param([string]$Arm = 'v32', [string]$Cache = '<repo>/build/cache_i')
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$tot = 0; $bad = 0; $found = 0
foreach ($f in (Get-ChildItem (Join-Path $here 'cases_n*.txt') | Sort-Object { [int]($_.BaseName -replace 'cases_n','') })) {
  $n = $f.BaseName -replace 'cases_n',''
  $cpu = Join-Path $here "cpu_cases_n$n.csv"; $gpu = Join-Path $here "gpu_cases_n$n.csv"
  & (Join-Path $here 'cpu_manifest32.exe') $f.FullName $cpu --threads 4 --cache-dir $Cache | Out-Null
  $o = & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $here 'gpurun.ps1') "cases-$n" (Join-Path $here "gpu\gpu_$Arm.exe") $f.FullName --reps 1 --label $Arm --csv $gpu 2>&1
  if (-not (Test-Path $gpu)) { Write-Host "n=$n GPU produced no csv: $($o | Select-String 'REFUSED|FATAL|failed')"; $bad++; continue }
  $c = Get-Content $cpu; $g = Get-Content $gpu
  $d = 0; for ($i = 0; $i -lt $c.Count; $i++) { if ($c[$i] -ne $g[$i]) { $d++ } }
  $nodes = ($c | % { [uint64]($_ -split ' ')[1] } | Measure-Object -Sum).Sum
  $fnd = ($c | % { [uint64]($_ -split ' ')[2] } | Measure-Object -Sum).Sum
  Write-Host ("n={0,2} stubs={1,2} nodes={2,10} solutions={3} mismatches={4}" -f $n, $c.Count, $nodes, $fnd, $d)
  $tot += $c.Count; $bad += $d; $found += $fnd
}
Write-Host "TOTAL stubs=$tot solutions=$found mismatches=$bad"
