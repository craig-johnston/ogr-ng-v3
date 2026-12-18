param([string]$Mask, [string]$Manifest, [int]$Ht, [int]$Pool)
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$cache = (Resolve-Path (Join-Path $here '..\..\v32\cache_v31')).Path
$env:OGR_TUNE_TRACE = '1'; $env:OGR_HOST_THREADS = "$Ht"
$o = Join-Path $here 'aff_out.txt'; $e = Join-Path $here 'aff_err.txt'
$p = Start-Process -FilePath (Join-Path $here 'gpu\gpt.exe') -ArgumentList (Join-Path $here $Manifest), '--quota', '2048', '--pool', $Pool, '--reps', '1', '--label', 'a', '--cache', $cache -RedirectStandardOutput $o -RedirectStandardError $e -PassThru -NoNewWindow
$p.ProcessorAffinity = [IntPtr][Convert]::ToInt64($Mask, 16)
$p.WaitForExit()
$r = (Get-Content $o | ? { $_ -like 'RESULT*' }) -join ' '; $t = (Get-Content $e | ? { $_ -like '*TRACE*' }) -join ' '
"mask=$Mask ht=$Ht pool=$Pool " + ($r -replace 'upload_sec.*','') + ' ' + ($t -replace '.*host_split_nodes','host_split_nodes')
