# Usage: gpu_ab32.ps1 <manifest> <rounds> <outfile> <arm>...   (arms = exe names gpu\gpu_<arm>.exe in v32\studies/gpu)
# Rotates the arms every round, one run per call, each call guarded by gpurun.ps1 (refuses if the GPU or CPU is busy). Appends RESULT lines.
param([string]$Manifest, [int]$Rounds, [string]$Out, [Parameter(ValueFromRemainingArguments=$true)]$Arms)
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$tag = [IO.Path]::GetFileNameWithoutExtension($Manifest)
for ($r = 0; $r -lt $Rounds; $r++) {
  for ($i = 0; $i -lt $Arms.Count; $i++) {
    $a = $Arms[($i + $r) % $Arms.Count]
    $o = & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $here 'gpurun.ps1') "$a-$tag-r$r" (Join-Path $here "gpu\gpu_$a.exe") (Join-Path $here $Manifest) --reps 1 --label "$a"
    $res = $o | ? { $_ -like 'RESULT*' -or $_ -like 'REFUSED*' }
    Add-Content $Out ("round=$r manifest=$tag " + ($res -join ' | '))
    Write-Host ("round=$r " + ($res -join ' | '))
  }
}
