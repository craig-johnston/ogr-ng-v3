# Usage: timed3.ps1 <label> <exe> [args...]   (round-3 CPU guard; gap vs v32\studies/timed.ps1: logs to v32r3\studies/runs.log, guards the pinned core and its SMT sibling, refuses when a compute/search process is present)
# Refuses above 25% total CPU, above 30% on the pinned logical CPU (OGR_PIN, default 10) or its sibling, or when any known compute process or CUDA compute app exists.
param([string]$Label, [string]$Exe, [Parameter(ValueFromRemainingArguments=$true)]$Rest)
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not $env:OGR_PIN) { $env:OGR_PIN = '10' }
$pin = [int]$env:OGR_PIN; $sib = $pin -bxor 1
$env:OGR_TABLES = (Resolve-Path (Join-Path $here '..\..\v32\cache_v31\ogr_v31_b16.tables')).Path
$log = Join-Path $here 'runs.log'
$s = (Get-Counter '\Processor(_Total)\% Processor Time',"\Processor($pin)\% Processor Time","\Processor($sib)\% Processor Time" -SampleInterval 1 -MaxSamples 3).CounterSamples
$tot = ($s | ? { $_.Path -like '*_total*' } | Measure-Object CookedValue -Average).Average
$cp  = ($s | ? { $_.Path -like "*($pin)*" } | Measure-Object CookedValue -Average).Average
$cs  = ($s | ? { $_.Path -like "*($sib)*" } | Measure-Object CookedValue -Average).Average
$bad = @(Get-Process -ErrorAction SilentlyContinue | ? { $_.Name -match '^(ogr_|dnetc|prover|gpu_|lab32|ph0|bench_|stub_queue|nvcc|cl|link|ml64|nasm|python)' -and $_.Id -ne $PID } | % { $_.Name })
$apps = ((& nvidia-smi) | Select-String -Pattern '^\|\s+\d+\s+N/A\s+N/A\s+\d+\s+C\s+' | % { $_.Line.Trim() }) -join ';'
$line = "{0} load_total={1:N1}% pin{2}={3:N1}% sib{4}={5:N1}% label={6} procs=[{7}] compute_apps=[{8}] cmd={9} {10}" -f (Get-Date -Format s), $tot, $pin, $cp, $sib, $cs, $Label, ($bad -join ','), $apps, $Exe, ($Rest -join ' ')
if ($tot -gt 25 -or $cp -gt 30 -or $cs -gt 30 -or $bad.Count -gt 0 -or $apps.Length -gt 0) { Add-Content $log ("REFUSED " + $line); Write-Host ("REFUSED (machine busy): " + $line); exit 3 }
Add-Content $log $line
Write-Host $line
$sw = [Diagnostics.Stopwatch]::StartNew()
Push-Location $here
& $Exe @Rest
$code = $LASTEXITCODE
Pop-Location
Add-Content $log ("  done wall={0:N1}s exit={1}" -f $sw.Elapsed.TotalSeconds, $code)
exit $code
