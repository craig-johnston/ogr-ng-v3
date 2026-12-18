# v3.2 CPU engine tests (counterpart of tests\engine\run_cpu_tests.ps1 for the engine-level steps):
#   golden-24 node-for-node against the scalar v3.2 reference and the frozen v3.2 table; canonical accounting against an independent brute-force
#   walk (random mixed-depth cuts, deep stubs, whole-tree totals); counting invariance (K = 1..4, mixed cuts, partial sets);
#   suspend/resume chains; (kill/resume and the table/checkpoint fuzz steps are added with the v3.2 queue integration).
#   -Quick  orders 12-15 only        -Cache <dir>  table cache directory      -SkipBuild
# Runs at below-normal priority with at most 4 threads. Exit code 0 only if every step passes.
param([switch]$Quick, [string]$Cache = (Join-Path $PSScriptRoot '..\..\_internal\work\v32\cache_v31'), [switch]$SkipBuild)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$Cache = (Resolve-Path $Cache).Path
if (-not $SkipBuild) { & cmd /c "`"$PSScriptRoot\build_cpu_v32.cmd`""; if ($LASTEXITCODE -ne 0) { throw 'v3.2 cpu build failed' } }
$T = Join-Path $root 'build\engine_tests_v32.exe'
$fail = 0
function Step([string]$name, [scriptblock]$body) {
  Write-Host "== $name"
  $t0 = Get-Date
  try { $ok = & $body } catch { Write-Host "   exception: $_"; $ok = $false }
  $s = ((Get-Date) - $t0).TotalSeconds
  if ($ok) { Write-Host ("   PASS {0} ({1:N0} s)" -f $name, $s) } else { Write-Host ("   FAIL {0}" -f $name); $script:fail++ }
}
function Tool([string[]]$a) { $o = & $T @a 2>&1 | Out-String; Write-Host $o.TrimEnd(); $LASTEXITCODE -eq 0 }

Step 'golden-24 (CPU engine = scalar reference = frozen v3.2 table; solutions = v3.1)' { Tool @('golden', $Cache) }
Step 'probe failures are reported (ancestor rejected by validation)' { Tool @('probefail', 14, '--cache-dir', $Cache) }
Step 'canonical accounting vs independent brute force (orders 12-13, random mixed-depth cuts incl. deep stubs)' {
  (Tool @('probex', 12, 1, 300, 4, '--cache-dir', $Cache)) -and (Tool @('probex', 12, 2, 300, 4, '--whole', '--cache-dir', $Cache)) -and
  (Tool @('probex', 13, 11, 300, 4, '--cache-dir', $Cache)) -and (Tool @('probex', 13, 12, 150, 4, '--whole', '--cache-dir', $Cache))
}
$orders = if ($Quick) { 14, 15 } else { 14, 15, 16, 17 }
foreach ($o in $orders) {
  Step "counting invariance order $o (K=1..4, mixed cuts, partial sets)" {
    $a = @('counts', $o, 4, $Cache); if ($o -le 16) { $a += '--empty' }; if ($o -eq 17) { $a += '--light' }; Tool $a
  }
}
Step 'suspend/resume chains order 14 K=2, order 15 K=3' { (Tool @('resume', 14, 2, 2, $Cache)) -and (Tool @('resume', 15, 3, 2, $Cache)) }
$R = Join-Path $root 'build\rule_tests_v32.exe'
function Rule([string[]]$x) { $o = & $R @x --cache-dir $Cache --rulers (Join-Path $root 'data\v32\optimal_rulers.txt') 2>&1 | Out-String; Write-Host $o.TrimEnd(); $LASTEXITCODE -eq 0 }
Step 'rule: embedded bank (CRC, loader, digit-mutation fuzz, structural negatives)' { Rule @('bank') }
Step 'rule: AVX2 gate == scalar spec gate (12M random states)' { Rule @('simd') }
Step 'rule: optimal rulers 2..30 both orientations, every prefix state; full per-node limit on the canonical orientation' { Rule @('witness') }
Step 'rule: random prefixes of orders 16-19 and witness suffixes of orders 21-30: engine == reference node for node, solution sets == v3.1' { Rule @('solve') }
Step 'rule: strict ceilings 622 / 679 next to 623 / 680 (engine == reference, strict <= inclusive per stub, bitmap width, proven bounds)' { Rule @('strict', (Join-Path $PSScriptRoot 'cases')) }
Step 'host-side screens: scalar keys == research keys on frozen samples, witnesses within their length, tampered certificate refused' {
  & (Join-Path $root 'build\screen_tests_v32.exe') (Join-Path $root 'data\v32') (Join-Path $PSScriptRoot 'cases') | Out-Host
  $LASTEXITCODE -eq 0
}
Step 'fuzz: corrupted v3.2 table caches and checkpoints are rejected cleanly (and a v3.1 cache is refused)' {
  & (Join-Path $root 'build\fuzz_tests_v32.exe') all $Cache $(if ($Quick) { 150 } else { 400 }) 7 | Out-Host
  $LASTEXITCODE -eq 0
}
$kill = @(@(14, 2), @(15, 1)); if (-not $Quick) { $kill += ,@(16, 1) }
foreach ($kc in $kill) {
  Step "kill/resume order $($kc[0]) K=$($kc[1]) (hard kill, kill during write, clean stop)" {
    & powershell -NoProfile -ExecutionPolicy Bypass -File "$PSScriptRoot\resume_kill_v32.ps1" -Order $kc[0] -K $kc[1] -Threads 4 -Rounds 6 -Build (Join-Path $root 'build') -Cache $Cache | Out-Host
    $LASTEXITCODE -eq 0
  }
}
if ($fail -eq 0) { Write-Host 'ALL V3.2 CPU ENGINE TESTS PASSED'; exit 0 } else { Write-Host "$fail V3.2 CPU ENGINE TEST(S) FAILED"; exit 1 }
