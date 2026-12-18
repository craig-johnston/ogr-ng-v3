# Usage: gpu3.ps1 <plan.csv> <rounds> <out.txt> <arm>...    arms = gp31 | gp32 (round-3 panel runners in .\gpu)
# One guarded run per call (gap vs v32\studies/gpu_ab32.ps1 + gpurun.ps1: arms and logs live in v32r3\lab; one clock/power sampler per sweep instead of per run).
# Guard: refuses if a CUDA compute app is listed, GPU utilisation > 40%, total CPU > 25%, or a compute/search process is running. Arms rotate every manifest and round.
param([string]$Plan, [int]$Rounds, [string]$Out, [Parameter(ValueFromRemainingArguments=$true)]$Arms)
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$cache = (Resolve-Path (Join-Path $here '..\..\v32\cache_v31')).Path
$log = Join-Path $here 'gpuruns.log'
function Guard($tag) {
  Start-Sleep -Seconds 3   # let the utilisation counter drain after our own previous run
  $apps = ((& nvidia-smi) | Select-String -Pattern '^\|\s+\d+\s+N/A\s+N/A\s+\d+\s+C\s+' | % { $_.Line.Trim() }) -join ';'
  $u = @(); 1..3 | % { $u += [int]((& nvidia-smi --query-gpu=utilization.gpu --format=csv,noheader,nounits).Trim()); Start-Sleep -Milliseconds 300 }
  $s = (Get-Counter '\Processor(_Total)\% Processor Time' -SampleInterval 1 -MaxSamples 2).CounterSamples
  $cpu = ($s | Measure-Object CookedValue -Average).Average
  $bad = @(Get-Process -ErrorAction SilentlyContinue | ? { $_.Name -match '^(ogr_|dnetc|prover|lab32|ph0|bench_|stub_queue|nvcc|cl|link|nasm)' } | % { $_.Name })
  $umax = ($u | Measure-Object -Maximum).Maximum
  $line = "{0} {1} gpu_util_max={2}% cpu_total={3:N1}% procs=[{4}] compute_apps=[{5}]" -f (Get-Date -Format s), $tag, $umax, $cpu, ($bad -join ','), $apps
  if ($apps.Length -gt 0 -or $umax -gt 40 -or $cpu -gt 25 -or $bad.Count -gt 0) { Add-Content $log ("REFUSED " + $line); return $null }
  $top = (Get-Process -ErrorAction SilentlyContinue | ? { $_.Name -match "^(node|python|java|pwsh)$" } | % { "{0}:{1}" -f $_.Name, [int]$_.CPU }) -join ","
  return $line + " interpreters=[$top]"
}
$rows = Import-Csv $Plan
$samp = Join-Path $here ("gpusamp_" + [IO.Path]::GetFileNameWithoutExtension($Plan) + ".csv")
$p = Start-Process -FilePath nvidia-smi -ArgumentList '--query-gpu=timestamp,clocks.sm,clocks.mem,temperature.gpu,power.draw,utilization.gpu,clocks_throttle_reasons.active','--format=csv','-lms','500' -RedirectStandardOutput $samp -NoNewWindow -PassThru
try {
for ($r = 0; $r -lt $Rounds; $r++) {
  for ($m = 0; $m -lt $rows.Count; $m++) {
    for ($i = 0; $i -lt $Arms.Count; $i++) {
      $a = $Arms[($i + $r + $m) % $Arms.Count]
      $man = $rows[$m].manifest
      $g = $null; for ($try = 0; $try -lt 6 -and -not $g; $try++) { if ($try) { Start-Sleep -Seconds 15 }; $g = Guard "round=$r manifest=$man arm=$a try=$try" }
      if (-not $g) { Add-Content $Out "REFUSED round=$r manifest=$man arm=$a"; Write-Host "REFUSED round=$r $man $a"; throw "machine busy" }
      Add-Content $log $g
      $t0 = Get-Date -Format s
      $o = & (Join-Path $here "gpu\$a.exe") (Join-Path $here $man) --quota 2048 --pool 32 --reps 1 --label $a --cache $cache 2>&1
      $res = ($o | ? { $_ -like 'RESULT*' }) -join ' '
      Add-Content $Out ("round=$r manifest=$man arm=$a t0=$t0 " + $res)
    }
  }
}
} finally { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue }
