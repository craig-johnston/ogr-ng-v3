# Usage: gpu_ab.ps1 <manifest> <rounds> <outfile> <exe-name>...   (exe names without path/extension, from gpu\)
# Runs the listed GPU panel runners in rotation (arm order shifts every round), one rep per call, each call guarded by gpurun.ps1.
param([string]$Manifest, [int]$Rounds, [string]$Out, [Parameter(ValueFromRemainingArguments=$true)]$Arms)
$cover = Split-Path -Parent $MyInvocation.MyCommand.Path
$tag = [IO.Path]::GetFileNameWithoutExtension($Manifest)
for ($r = 0; $r -lt $Rounds; $r++) {
  for ($i = 0; $i -lt $Arms.Count; $i++) {
    $a = $Arms[($i + $r) % $Arms.Count]
    $o = & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $cover 'gpurun.ps1') "$a-$tag-r$r" (Join-Path $cover "gpu\gpu_$a.exe") $Manifest --reps 1 --label "$a" --csv (Join-Path $cover "gpu\csv_$a-$tag.csv")
    $res = $o | ? { $_ -like 'RESULT*' -or $_ -like 'REFUSED*' }
    Add-Content $Out ("round=$r manifest=$tag " + ($res -join ' | '))
    Write-Host ("round=$r " + ($res -join ' | '))
  }
}
