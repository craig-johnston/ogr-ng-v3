Get-Process | Sort-Object CPU -Descending | Select-Object -First 10 Name,Id,@{n='CPUs';e={[int]$_.CPU}},@{n='MB';e={[int]($_.WS/1MB)}},PriorityClass | Format-Table -AutoSize
(Get-Counter '\Processor(_Total)\% Processor Time').CounterSamples.CookedValue
