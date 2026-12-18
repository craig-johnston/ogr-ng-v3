# prints average total / cpu0 / cpu1 load over N seconds and the top CPU consumers
param([int]$Sec = 5)
$s = (Get-Counter '\Processor(_Total)\% Processor Time','\Processor(0)\% Processor Time','\Processor(1)\% Processor Time' -SampleInterval 1 -MaxSamples $Sec).CounterSamples
$g = $s | Group-Object { $_.Path }
($g | % { '{0}={1:N1}' -f $_.Name.Substring($_.Name.IndexOf('(')), ($_.Group | Measure-Object CookedValue -Average).Average }) -join ' '
$a = Get-Process | Select Id,Name,@{n='cpu';e={$_.TotalProcessorTime.TotalSeconds}}
Start-Sleep 3
$b = Get-Process | Select Id,Name,@{n='cpu';e={$_.TotalProcessorTime.TotalSeconds}}
$b | % { $x=$_; $p = $a | ? { $_.Id -eq $x.Id }; if ($p) { [pscustomobject]@{Name=$x.Name;Id=$x.Id;cpu_pct_of_core=[math]::Round(($x.cpu-$p.cpu)/3*100,1)} } } | Sort cpu_pct_of_core -desc | select -first 6 | ft -auto | out-string
