# Usage: gpurun.ps1 <label> <exe> [args...]
# Confirms nothing else uses the GPU (compute apps, utilisation) and the CPU is quiet, samples GPU clocks/power/temp during the run,
# logs everything to gpuruns.log, then runs the panel runner.
param([string]$RunTag, [string]$Exe, [Parameter(ValueFromRemainingArguments=$true)]$Rest)
$cover = Split-Path -Parent $MyInvocation.MyCommand.Path
$log = Join-Path $cover 'gpuruns.log'
$apps = ((& nvidia-smi) | Select-String -Pattern '^\|\s+\d+\s+N/A\s+N/A\s+\d+\s+C\s+' | % { $_.Line.Trim() }) -join ';'
Start-Sleep -Seconds 3
$u = @(); 1..4 | % { $u += [int]((& nvidia-smi --query-gpu=utilization.gpu --format=csv,noheader,nounits).Trim()); Start-Sleep -Milliseconds 500 }
$umax = ($u | Measure-Object -Maximum).Maximum
$s = (Get-Counter '\Processor(_Total)\% Processor Time' -SampleInterval 1 -MaxSamples 3).CounterSamples
$cpu = ($s | Measure-Object CookedValue -Average).Average
$line = "{0} label={1} gpu_util_max={2}% cpu_total={3:N1}% compute_apps=[{4}] cmd={5} {6}" -f (Get-Date -Format s), $RunTag, $umax, $cpu, $apps, $Exe, ($Rest -join ' ')
if ($apps.Trim().Length -gt 0 -or $umax -gt 40 -or $cpu -gt 30) { Add-Content $log ("REFUSED " + $line); Write-Host ("REFUSED: " + $line); exit 3 }
Add-Content $log $line
Write-Host $line
$samp = Join-Path $cover "gpusamp_$RunTag.csv"
$p = Start-Process -FilePath nvidia-smi -ArgumentList '--query-gpu=timestamp,clocks.sm,clocks.mem,temperature.gpu,power.draw,utilization.gpu,clocks_throttle_reasons.active','--format=csv','-lms','500' -RedirectStandardOutput $samp -NoNewWindow -PassThru
$sw = [Diagnostics.Stopwatch]::StartNew()
& $Exe @Rest
$code = $LASTEXITCODE
Stop-Process -Id $p.Id -Force
$rows = Import-Csv $samp | ? { [int]($_.' utilization.gpu [%]' -replace '[^0-9]','') -gt 50 }
if ($rows) {
  $clk = $rows | % { [int]($_.' clocks.sm [MHz]' -replace '[^0-9]','') }
  $pw = $rows | % { [double]($_.' power.draw [W]' -replace '[^0-9.]','') }
  $tp = $rows | % { [int]($_.' temperature.gpu') }
  Add-Content $log ("  busy-sample sm_clock MHz min/mean/max = {0}/{1:N0}/{2}  power W mean={3:N0}  temp C max={4}  samples={5}" -f ($clk | Measure-Object -Minimum).Minimum, ($clk | Measure-Object -Average).Average, ($clk | Measure-Object -Maximum).Maximum, ($pw | Measure-Object -Average).Average, ($tp | Measure-Object -Maximum).Maximum, $rows.Count)
}
Add-Content $log ("  done wall={0:N1}s exit={1}" -f $sw.Elapsed.TotalSeconds, $code)
Remove-Item $samp -ErrorAction SilentlyContinue
exit $code
