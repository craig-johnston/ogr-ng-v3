param([string]$Mask, [int]$Threads, [string]$Manifest = 'gp/cpu_man29.txt', [string]$Extra = '')
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$exe = (Resolve-Path (Join-Path $here '..\..\..\..\tools\ogr_search\bin\ogr_search.exe')).Path
$cache = (Resolve-Path (Join-Path $here '..\..\v32\cache_v31')).Path
$o = Join-Path $here 'aff_cpu_out.txt'
$a = @('--order','29','--manifest',(Join-Path $here $Manifest),'--allow-overlap','--engine','cpu','--threads',"$Threads",'--normal','--cache-dir',$cache,'--quiet') + @($Extra.Split(' ') | ? { $_ })
$p = Start-Process -FilePath $exe -ArgumentList $a -RedirectStandardOutput $o -PassThru -NoNewWindow
$p.ProcessorAffinity = [IntPtr][Convert]::ToInt64($Mask, 16)
$p.WaitForExit()
$r = (Get-Content $o | ? { $_ -like 'RESULT*' }) -join ' '
"mask=$Mask threads=$Threads " + (($r -split ' ' | ? { $_ -match '^(stub_nodes|wall_sec|nodes_per_sec)=' }) -join ' ')
