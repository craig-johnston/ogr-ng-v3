# v3.2 CUDA engine tests (counterpart of tests\engine\run_gpu_tests.ps1). Needs a free GPU, the CUDA toolkit (CUDA_PATH) and the v3.2 CPU tools
# (tests\engine_v32\build_cpu_v32.cmd). Exit codes are read correctly (the v3.1 script's Start-Process ExitCode is $null) and failure words are
# matched case-sensitively.
#   1. --verify              24 golden vectors GPU (SW16 = SW8) == host reference == frozen v3.2 table, 32 selftests, multi-solution fixture
#   2. --test-inflight       interrupt after N slices, resume 4 times, compare with an uninterrupted run
#   3. --test-ctrlc          child killed with CTRL_BREAK, then resumed from its checkpoint
#   4. cases                 per-order solution-bearing cases (custom orders 16..19, witness suffixes 21..30, golden stubs): GPU queue totals
#                            (nodes, found, XOR digest) == v3.2 CPU queue totals
#   5. counting invariance   order 14 K=2,3,4: canonical 91,058,653 for every cut (WT-free profile)
#   6. hard-kill resume      order 16 K=3 killed 3 times: canonical 12,043,794,152, digest 0xC8E4794B2D2FB47D
param(
  [string]$Arch = 'sm_89',
  [string]$Build = (Join-Path $PSScriptRoot '..\..\build'),
  [string]$Cache = (Join-Path $PSScriptRoot '..\..\_internal\work\v32\cache_v31'),
  [switch]$SkipBuild
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
New-Item -ItemType Directory -Force $Build | Out-Null
$Build = (Resolve-Path $Build).Path
$Cache = (Resolve-Path $Cache).Path
if (-not $env:CUDA_PATH) { $env:CUDA_PATH = '<cuda-toolkit>' }
$exe = Join-Path $Build "gpu_engine_v32_$Arch.exe"
$tests = Join-Path $Build 'gpu_test_tmp_v32'
New-Item -ItemType Directory -Force $tests | Out-Null
if (-not $SkipBuild) {
  & cmd /c "`"$PSScriptRoot\build_gpu_v32.cmd`" $Arch"
  if ($LASTEXITCODE -ne 0) { throw 'v3.2 gpu build failed' }
}
$cpuTool = Join-Path $Build 'engine_tests_v32.exe'
$cpuQueue = Join-Path $Build 'stub_queue_v32.exe'
Get-ChildItem $tests -Filter '*.ckpt*' -ErrorAction SilentlyContinue | Remove-Item -Force
$fail = 0
function Step([string]$name, [scriptblock]$body) {
  Write-Host "== $name"
  try { $ok = & $body } catch { Write-Host "   exception: $_"; $ok = $false }
  if ($ok) { Write-Host "   PASS $name" } else { Write-Host "   FAIL $name"; $script:fail++ }
}
function Run-Gpu([string[]]$a, [int]$timeoutSec = 3600) {
  $out = Join-Path $tests ("run_" + [guid]::NewGuid().ToString('N') + '.txt')
  $p = Start-Process -FilePath $exe -ArgumentList (@('--cache-dir', "`"$Cache`"", '--tmp-dir', "`"$tests`"") + $a) -PassThru -NoNewWindow -RedirectStandardOutput $out -RedirectStandardError "$out.err"
  $null = $p.Handle   # keeps the process handle open so that ExitCode is available after WaitForExit(ms)
  if (-not $p.WaitForExit($timeoutSec * 1000)) { Stop-Process -Id $p.Id -Force; throw 'timeout' }
  $p.WaitForExit()
  [pscustomobject]@{ Code = $p.ExitCode; Text = (Get-Content $out -Raw) + (Get-Content "$out.err" -Raw) }
}
$totRe = 'nodes=(\d+) \| canonical_nodes=(\d+) \| found=(\d+) \| first_len=(\d+) \| sol_digest=(0x[0-9A-F]+)'

Step 'verify (golden consensus, v3.2 frozen values)' { $r = Run-Gpu @('--verify'); $r.Code -eq 0 -and $r.Text -cnotmatch 'FATAL|FAIL' -and $r.Text -match 'PASS\] 32/32' }
Step 'in-flight save/restore' { $r = Run-Gpu @('--test-inflight', '--stubs', '40'); $r.Code -eq 0 -and $r.Text -match '\[PASS\] in-flight' }
Step 'ctrl-break + resume' { $r = Run-Gpu @('--test-ctrlc'); $r.Code -eq 0 -and $r.Text -match 'PASS\] Ctrl\+C' }

Step 'cases: GPU queue == CPU queue per order (nodes, solutions, digest)' {
  $ok = $true
  foreach ($f in (Get-ChildItem (Join-Path $PSScriptRoot 'cases\queue_n*.txt') | Sort-Object { [int]($_.BaseName -replace 'queue_n','') })) {
    $n = $f.BaseName -replace 'queue_n',''
    $ck = Join-Path $tests "cpu_cases_$n.ckpt"; Remove-Item "$ck*" -ErrorAction SilentlyContinue
    $c = & $cpuQueue --manifest $f.FullName --state $ck --threads 2 --cache-dir $Cache 2>&1 | Out-String
    $g = Run-Gpu @('--run-queue', '--manifest', "`"$($f.FullName)`"", '--ckpt', "`"$tests\cases_$n.ckpt`"")
    $cm = [regex]::Match($c, 'nodes=(\d+) \| canonical_nodes=(\d+) \| found=(\d+) \| first_len=(\d+) \| xor_digest=(0x[0-9A-F]+)')
    $gm = [regex]::Match($g.Text, $totRe)
    $same = $cm.Success -and $gm.Success -and $cm.Groups[1].Value -eq $gm.Groups[1].Value -and $cm.Groups[2].Value -eq $gm.Groups[2].Value -and
            $cm.Groups[3].Value -eq $gm.Groups[3].Value -and $cm.Groups[4].Value -eq $gm.Groups[4].Value -and $cm.Groups[5].Value -eq $gm.Groups[5].Value
    Write-Host ("   n={0,2} cpu nodes={1} found={2} | gpu nodes={3} found={4} {5}" -f $n, $cm.Groups[1].Value, $cm.Groups[3].Value, $gm.Groups[1].Value, $gm.Groups[3].Value, $(if ($same) { 'equal' } else { 'DIFFER' }))
    $ok = $ok -and $same
    Remove-Item "$ck*", "$tests\cases_$n.ckpt*" -ErrorAction SilentlyContinue
  }
  $ok
}

Step 'counting invariance (order 14 K=2,3,4)' {
  $vals = @()
  foreach ($k in 2, 3, 4) {
    $man = Join-Path $tests "o14k$k.txt"
    & $cpuTool gen 14 $k $man $Cache | Out-Null
    $r = Run-Gpu @('--run-queue', '--manifest', "`"$man`"", '--ckpt', "`"$tests\inv$k.ckpt`"") 7200
    $m = [regex]::Match($r.Text, $totRe)
    if (-not $m.Success) { throw "no totals for K=$k" }
    Write-Host "   K=$k raw=$($m.Groups[1].Value) canonical=$($m.Groups[2].Value) found=$($m.Groups[3].Value) first_len=$($m.Groups[4].Value) digest=$($m.Groups[5].Value)"
    $vals += ,@($m.Groups[2].Value, $m.Groups[3].Value, $m.Groups[4].Value, $m.Groups[5].Value)
  }
  $ref = ($vals[0] -join ',')
  ($vals | Where-Object { ($_ -join ',') -ne $ref }).Count -eq 0 -and $vals[0][0] -eq '91058653' -and $vals[0][3] -eq '0x26351547372F4DEB'
}

Step 'hard-kill resume (order 16 K=3)' {
  $man = Join-Path $tests 'o16k3.txt'
  & $cpuTool gen 16 3 $man $Cache | Out-Null
  $ck = Join-Path $tests 'kill.ckpt'
  foreach ($s in '', '.tmp', '.prev') { Remove-Item "$ck$s" -ErrorAction SilentlyContinue }
  $rng = New-Object System.Random 7
  foreach ($round in 1..3) {
    $out = Join-Path $tests "kill_$round.txt"
    $p = Start-Process -FilePath $exe -ArgumentList @('--cache-dir', "`"$Cache`"", '--tmp-dir', "`"$tests`"", '--run-queue', '--manifest', "`"$man`"", '--ckpt', "`"$ck`"", '--ckpt-sec', '2', '--quota', '4096') -PassThru -NoNewWindow -RedirectStandardOutput $out -RedirectStandardError "$out.err"
    if ($p.WaitForExit(2000 + $rng.Next(0, 4000))) { break }
    Stop-Process -Id $p.Id -Force; $p.WaitForExit()
    Write-Host "   round $round killed"
  }
  $r = Run-Gpu @('--run-queue', '--manifest', "`"$man`"", '--ckpt', "`"$ck`"", '--ckpt-sec', '2', '--quota', '4096') 7200
  $m = [regex]::Match($r.Text, $totRe)
  Write-Host "   resumed total: raw=$($m.Groups[1].Value) canonical=$($m.Groups[2].Value) found=$($m.Groups[3].Value) first_len=$($m.Groups[4].Value) digest=$($m.Groups[5].Value)"
  $m.Success -and $m.Groups[2].Value -eq '12043794152' -and $m.Groups[3].Value -eq '1' -and $m.Groups[4].Value -eq '177' -and $m.Groups[5].Value -eq '0xC8E4794B2D2FB47D'
}

if ($fail -eq 0) { Write-Host 'ALL V3.2 GPU TESTS PASSED'; exit 0 } else { Write-Host "$fail V3.2 GPU TEST(S) FAILED"; exit 1 }
