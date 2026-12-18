# CPU engine test suite: frozen counts, stub-invariant node counting, suspend/resume and kill/resume exactness.
#   -Quick           orders 14-15 only (minutes); default also runs orders 16-17 (long) -- add -Order18 for the big one
#   -Selftest32 <f>  manifest of the 32 official selftests (expects 36,693,580 nodes); skipped if not given
#   -Cache <dir>     table cache directory (default <Build>/cache); built on first use from <dir>/choose16.bin or from -Choose16 <file>
#   -SkipBuild
# Runs at below-normal priority, at most 4 threads. Exit code 0 only if every step passes.
param(
  [switch]$Quick,
  [switch]$Order18,
  [string]$Selftest32 = '',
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
if (-not $SkipBuild) { & cmd /c "`"$PSScriptRoot\build_cpu.cmd`""; if ($LASTEXITCODE -ne 0) { throw 'cpu build failed' } }
$T = Join-Path $Build 'engine_tests.exe'
$Q = Join-Path $Build 'stub_queue_v31.exe'
$fail = 0
function Step([string]$name, [scriptblock]$body) {
  Write-Host "== $name"
  $t0 = Get-Date
  try { $ok = & $body } catch { Write-Host "   exception: $_"; $ok = $false }
  $s = ((Get-Date) - $t0).TotalSeconds
  if ($ok) { Write-Host ("   PASS {0} ({1:N0} s)" -f $name, $s) } else { Write-Host ("   FAIL {0}" -f $name); $script:fail++ }
}
function Tool([string[]]$a) { $o = & $T @a 2>&1 | Out-String; Write-Host $o.TrimEnd(); $LASTEXITCODE -eq 0 }

Step 'golden-20 + OGR-30 frozen node counts' { Tool @('golden', $Cache) }
if ($Selftest32) { Step '32 selftests = 36,693,580 nodes' { Tool @('manifest', $Selftest32, '36693580', $Cache) } }
$F = Join-Path $Build 'fuzz_tests.exe'
function Fuzz([string[]]$a) {
  $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'   # the tools log warnings on stderr (e.g. a rejected tampered state): not an error here
  $o = & $F @a 2>&1 | Out-String; $c = $LASTEXITCODE
  $ErrorActionPreference = $old
  Write-Host $o.TrimEnd(); $c -eq 0
}
Step 'probe failures are reported (ancestor rejected by validation)' { Tool @('probefail', 14, '--cache-dir', $Cache) }
Step 'canonical accounting vs independent brute force (orders 12-13, random mixed-depth cuts incl. deep stubs)' {
  (Tool @('probex', 12, 1, 300, 4, '--cache-dir', $Cache)) -and (Tool @('probex', 12, 2, 300, 4, '--whole', '--cache-dir', $Cache)) -and
  (Tool @('probex', 13, 11, 300, 4, '--cache-dir', $Cache)) -and (Tool @('probex', 13, 12, 150, 4, '--whole', '--cache-dir', $Cache))
}
if (-not $Quick) {
  Step 'canonical accounting vs brute force, order 14 whole tree = 90,996,097' { Tool @('probex', 14, 21, 300, 4, '--whole', '--expect', '90996097', '--cache-dir', $Cache) }
}
Step 'table cache fuzz (bit flips, truncation, directory perturbation, self-consistent wrong tables)' { Fuzz @('cache', $Cache, $(if ($Quick) { 60 } else { 200 }), 1) }
Step 'wrong self-consistent cache is rejected and rebuilt' { Fuzz @('rebuild', $Cache) }
Step 'checkpoint fuzz (text mutations, tampered in-flight states)' { Fuzz @('ckpt', $Cache, $(if ($Quick) { 60 } else { 200 }), 1) }
Step 'u128 queue accumulator + checkpoint round trip' { $o = & $Q --test-u128-overflow --cache-dir $Cache 2>&1 | Out-String; Write-Host $o.TrimEnd(); $LASTEXITCODE -eq 0 }

$orders = if ($Quick) { 14, 15 } else { 14, 15, 16, 17 }
if ($Order18) { $orders += 18 }
foreach ($o in $orders) {
  Step "counting invariance order $o (K=1..4, mixed cuts, partial sets)" {
    $a = @('counts', $o, 4, $Cache); if ($o -le 16) { $a += '--empty' }; if ($o -eq 17) { $a += '--light' }; if ($o -ge 18) { $a += '--only3', '--expect', '68250124016' }; Tool $a
  }
}
Step 'suspend/resume chains order 14 K=2, order 15 K=3' { (Tool @('resume', 14, 2, 2, $Cache)) -and (Tool @('resume', 15, 3, 2, $Cache)) }
foreach ($o in $orders | Where-Object { $_ -le 17 }) {
  $k = if ($o -le 14) { 2 } else { 1 }; $req = if ($o -ge 16) { @('-RequireInflight') } else { @() }
  Step "kill/resume order $o K=$k (hard kill, kill during write, clean stop)" {
    $c16 = if ($Choose16) { @('-Choose16', $Choose16) } else { @() }
    & powershell -NoProfile -ExecutionPolicy Bypass -File "$PSScriptRoot\resume_kill.ps1" -Order $o -K $k -Threads 4 -Rounds 6 -Build $Build -Cache $Cache @c16 @req | Out-Host
    $LASTEXITCODE -eq 0
  }
}
if ($fail -eq 0) { Write-Host 'ALL CPU TESTS PASSED'; exit 0 } else { Write-Host "$fail CPU TEST(S) FAILED"; exit 1 }
