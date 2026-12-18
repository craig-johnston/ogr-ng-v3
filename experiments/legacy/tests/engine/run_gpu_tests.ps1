# GPU engine tests for the in-flight state save/restore and the counting flag (UNTESTED when written: the GPU was busy).
# Runs on the GPU; the CPU counterparts are tests\engine\run_cpu_tests.ps1. Needs a free GPU and the CUDA toolkit.
#   -Arch sm_89 | sm_90     -Build $dir (default <repo>\build)     -Cache <cache dir>   -SkipBuild
# Steps (each prints PASS/FAIL; exit code 0 only if all pass):
#   1. build the engine
#   2. --verify                 consensus verification of the frozen golden vectors (GPU == frozen values)
#   3. --test-inflight          interrupt after N slices, resume 4 times, compare totals with an uninterrupted run
#   4. --test-ctrlc             child process killed with CTRL_BREAK, then resumed from its checkpoint
#   5. counting invariance      order 14 as K=2,3,4 stub sets through --run-queue --manifest: canonical_nodes must be
#                               90996097 for every cut (raw `nodes` differs) and equal the CPU engine value
#   6. hard-kill resume         order 16 K=3 queue killed 3 times at random times and resumed; totals == uninterrupted
param(
  [string]$Arch = 'sm_89',
  [string]$Build = (Join-Path $PSScriptRoot '..\..\build'),
  [string]$Cache = '',
  [string]$Choose16 = '',
  [switch]$SkipBuild
)
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force $Build | Out-Null
$Build = (Resolve-Path $Build).Path
if (-not $Cache) { $Cache = Join-Path $Build 'cache' }
if ($Choose16 -and -not (Test-Path (Join-Path $Cache 'ogr_v31_b16.tables'))) { New-Item -Force -ItemType Directory $Cache | Out-Null; Copy-Item $Choose16 (Join-Path $Cache 'choose16.bin') -Force }
$exe = Join-Path $Build "gpu_engine_$Arch.exe"
$tests = Join-Path $Build 'gpu_test_tmp'
New-Item -ItemType Directory -Force $tests | Out-Null
if (-not $SkipBuild) { & cmd /c "`"$PSScriptRoot\build_gpu.cmd`" $Arch"; if ($LASTEXITCODE -ne 0) { throw 'gpu build failed' } }

$fail = 0
function Step([string]$name, [scriptblock]$body) {
  Write-Host "== $name"
  try { $ok = & $body } catch { Write-Host "   exception: $_"; $ok = $false }
  if ($ok) { Write-Host "   PASS $name" } else { Write-Host "   FAIL $name"; $script:fail++ }
}
function Run-Gpu([string[]]$a, [int]$timeoutSec = 3600) {
  $out = Join-Path $tests ("run_" + [guid]::NewGuid().ToString('N') + '.txt')
  $p = Start-Process -FilePath $exe -ArgumentList (@('--cache-dir', "`"$Cache`"", '--tmp-dir', "`"$tests`"") + $a) -PassThru -NoNewWindow -RedirectStandardOutput $out -RedirectStandardError "$out.err"
  if (-not $p.WaitForExit($timeoutSec * 1000)) { Stop-Process -Id $p.Id -Force; throw 'timeout' }
  [pscustomobject]@{ Code = $p.ExitCode; Text = (Get-Content $out -Raw) + (Get-Content "$out.err" -Raw); File = $out }
}

Step 'verify (golden consensus)'      { $r = Run-Gpu @('--verify'); $r.Code -eq 0 -and $r.Text -notmatch 'FATAL|FAIL' }
Step 'in-flight save/restore'         { $r = Run-Gpu @('--test-inflight', '--stubs', '40'); Write-Host ($r.Text -split "`n" | Select-String 'InflightTest'); $r.Code -eq 0 -and $r.Text -match '\[PASS\] in-flight' }
Step 'ctrl-break + resume'            { $r = Run-Gpu @('--test-ctrlc'); $r.Code -eq 0 -and $r.Text -match 'PASS\] Ctrl\+C' }

Step 'counting invariance (order 14 K=2,3,4)' {
  $cpuTool = Join-Path $Build 'engine_tests.exe'
  if (-not (Test-Path $cpuTool)) { throw 'build the CPU tools first (tests\engine\build_cpu.cmd)' }
  $vals = @()
  foreach ($k in 2, 3, 4) {
    $man = Join-Path $tests "o14k$k.txt"
    & $cpuTool gen 14 $k $man $Cache | Out-Null
    $r = Run-Gpu @('--run-queue', '--manifest', "`"$man`"", '--ckpt', "`"$tests\inv$k.ckpt`"") 7200
    $m = [regex]::Match($r.Text, 'nodes=(\d+) \| canonical_nodes=(\d+) \| found=(\d+) \| first_len=(\d+) \| sol_digest=(0x[0-9A-F]+)')
    if (-not $m.Success) { throw "no totals for K=$k" }
    Write-Host "   K=$k raw=$($m.Groups[1].Value) canonical=$($m.Groups[2].Value) found=$($m.Groups[3].Value) first_len=$($m.Groups[4].Value) digest=$($m.Groups[5].Value)"
    $vals += ,@($m.Groups[2].Value, $m.Groups[3].Value, $m.Groups[4].Value, $m.Groups[5].Value)
  }
  $ref = ($vals[0] -join ',')
  ($vals | Where-Object { ($_ -join ',') -ne $ref }).Count -eq 0 -and $vals[0][0] -eq '90996097' -and $vals[0][3] -eq '0x26351547372F4DEB'
}

Step 'hard-kill resume (order 16 K=3)' {
  $cpuTool = Join-Path $Build 'engine_tests.exe'
  $man = Join-Path $tests 'o16k3.txt'
  & $cpuTool gen 16 3 $man $Cache | Out-Null
  $ck = Join-Path $tests 'kill.ckpt'
  foreach ($s in '', '.tmp', '.prev') { Remove-Item "$ck$s" -ErrorAction SilentlyContinue }
  $rng = New-Object System.Random 7
  foreach ($round in 1..3) {
    $out = Join-Path $tests "kill_$round.txt"
    $p = Start-Process -FilePath $exe -ArgumentList @('--cache-dir', "`"$Cache`"", '--tmp-dir', "`"$tests`"", '--run-queue', '--manifest', "`"$man`"", '--ckpt', "`"$ck`"", '--ckpt-sec', '2', '--quota', '4096') -PassThru -NoNewWindow -RedirectStandardOutput $out -RedirectStandardError "$out.err"
    if ($p.WaitForExit(2000 + $rng.Next(0, 6000))) { break }
    Stop-Process -Id $p.Id -Force; $p.WaitForExit()
    Write-Host "   round $round killed"
  }
  $r = Run-Gpu @('--run-queue', '--manifest', "`"$man`"", '--ckpt', "`"$ck`"", '--ckpt-sec', '2', '--quota', '4096') 7200
  $m = [regex]::Match($r.Text, 'nodes=(\d+) \| canonical_nodes=(\d+) \| found=(\d+) \| first_len=(\d+) \| sol_digest=(0x[0-9A-F]+)')
  Write-Host "   resumed total: raw=$($m.Groups[1].Value) canonical=$($m.Groups[2].Value) found=$($m.Groups[3].Value) first_len=$($m.Groups[4].Value) digest=$($m.Groups[5].Value)"
  $m.Success -and $m.Groups[2].Value -eq '13083018078' -and $m.Groups[3].Value -eq '1' -and $m.Groups[4].Value -eq '177' -and $m.Groups[5].Value -eq '0xC8E4794B2D2FB47D'
}

if ($fail -eq 0) { Write-Host 'ALL GPU TESTS PASSED'; exit 0 } else { Write-Host "$fail GPU TEST(S) FAILED"; exit 1 }
