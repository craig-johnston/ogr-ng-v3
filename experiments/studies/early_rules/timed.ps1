# Usage: timed.ps1 <label> <exe> [args...]   (runs from v32\lab, which holds the price certificates and panels)
# Same guard as cover\timed.ps1: samples machine load for 3 s before the run, refuses to run if the machine is busy,
# logs load + command + wall time to runs.log. Tables come from the v3.1 cache copy in v32\cache_v31.
param([string]$Label, [string]$Exe, [Parameter(ValueFromRemainingArguments=$true)]$Rest)
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$env:OGR_TABLES = (Resolve-Path (Join-Path $here '..\cache_v31\ogr_v31_b16.tables')).Path
$log = Join-Path $here 'runs.log'
$s = (Get-Counter '\Processor(_Total)\% Processor Time','\Processor(0)\% Processor Time','\Processor(1)\% Processor Time' -SampleInterval 1 -MaxSamples 3).CounterSamples
$tot = ($s | ? { $_.Path -like '*_total*' } | Measure-Object CookedValue -Average).Average
$c0  = ($s | ? { $_.Path -like '*(0)*' } | Measure-Object CookedValue -Average).Average
$c1  = ($s | ? { $_.Path -like '*(1)*' } | Measure-Object CookedValue -Average).Average
$line = "{0} load_total={1:N1}% cpu0={2:N1}% cpu1={3:N1}% label={4} cmd={5} {6}" -f (Get-Date -Format s), $tot, $c0, $c1, $Label, $Exe, ($Rest -join ' ')
if ($tot -gt 25 -or $c0 -gt 30) { Add-Content $log ("REFUSED " + $line); Write-Host ("REFUSED (machine busy): " + $line); exit 3 }
Add-Content $log $line
Write-Host $line
$sw = [Diagnostics.Stopwatch]::StartNew()
Push-Location $here
& $Exe @Rest
$code = $LASTEXITCODE
Pop-Location
Add-Content $log ("  done wall={0:N1}s exit={1}" -f $sw.Elapsed.TotalSeconds, $code)
exit $code
