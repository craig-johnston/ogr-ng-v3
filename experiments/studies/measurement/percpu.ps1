param([int]$Sec = 10)
$s = (Get-Counter '\Processor(*)\% Processor Time' -SampleInterval 1 -MaxSamples $Sec).CounterSamples
$r = $s | Group-Object InstanceName | % { [pscustomobject]@{cpu=$_.Name; avg=[math]::Round(($_.Group | Measure-Object CookedValue -Average).Average,1)} } | Sort-Object { if ($_.cpu -eq '_total') { 999 } else { [int]$_.cpu } }
($r | % { "{0}={1}" -f $_.cpu,$_.avg }) -join ' '
