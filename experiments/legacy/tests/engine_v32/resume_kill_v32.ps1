# Derived from tests/engine/resume_kill.ps1 (frozen v3.1, not edited) by _internal/work/v32/tools/derive_queue.js for the v3.2 profile.
# Kill / resume exactness test for the CPU stub queue.
# Runs one reference pass, then repeatedly interrupts a second pass (hard kill at a random time, hard kill while a
# checkpoint is being written, or a clean stop request) and resumes it from the checkpoint until it completes.
# The final nodes / canonical_nodes / found / first_len / digest must equal the reference run.
param(
  [int]$Order = 15,
  [int]$K = 2,
  [int]$Threads = 4,
  [int]$Rounds = 8,
  [double]$CheckpointSec = 1.0,
  [string]$Build = (Join-Path $PSScriptRoot '..\..\build'),
  [string]$Cache = '',
  [string]$Choose16 = '',
  [int]$Seed = 1,
  [switch]$RequireInflight
)
$ErrorActionPreference = 'Stop'
if ($Threads -gt 4) { $Threads = 4 }
$Build = (Resolve-Path $Build).Path
if (-not $Cache) { $Cache = Join-Path $Build 'cache' }
if ($Choose16 -and -not (Test-Path (Join-Path $Cache 'ogr_v31_b16.tables'))) { New-Item -Force -ItemType Directory $Cache | Out-Null; Copy-Item $Choose16 (Join-Path $Cache 'choose16.bin') -Force }
$Q = Join-Path $Build 'stub_queue_v32.exe'
$T = Join-Path $Build 'engine_tests_v32.exe'
$work = Join-Path $Build "kill_o${Order}_k$K"
New-Item -ItemType Directory -Force $work | Out-Null
Remove-Item "$work\*" -Force -ErrorAction SilentlyContinue
$man = "$work\manifest.txt"
& $T gen $Order $K $man $Cache | Out-Null

function Summary([string]$text) {
  $m = [regex]::Matches($text, '\[Queue (COMPLETE|INTERRUPTED_SAVED)\][^\r\n]*')
  if ($m.Count -eq 0) { return $null }
  $m[$m.Count - 1].Value
}
function Key([string]$line) {
  $f = @{}
  foreach ($k in 'nodes','canonical_nodes','found','first_len','xor_digest') { if ($line -match "\b$k=([0-9A-Fa-fx]+)") { $f[$k] = $Matches[1] } }
  "nodes=$($f.nodes) canonical=$($f.canonical_nodes) found=$($f.found) first_len=$($f.first_len) digest=$($f.xor_digest)"
}
function Run-Queue([string]$state, [string[]]$extra, [double]$killAfter, [string]$log) {
  $qargs = @('--manifest', $man, '--state', $state, '--threads', $Threads, '--cache-dir', $Cache, '--checkpoint-sec', $CheckpointSec) + $extra
  $p = Start-Process -FilePath $Q -ArgumentList $qargs -PassThru -NoNewWindow -RedirectStandardOutput $log -RedirectStandardError "$log.err"
  $null = $p.Handle
  try { $p.PriorityClass = 'BelowNormal' } catch {}
  if ($killAfter -gt 0) {
    if (-not $p.WaitForExit([int]($killAfter * 1000))) { Stop-Process -Id $p.Id -Force; $p.WaitForExit(); return 'killed' }
  } else { $p.WaitForExit() }
  return "exit$($p.ExitCode)"
}

Write-Host "== reference (uninterrupted), order $Order K=$K, $Threads threads"
$sw = [Diagnostics.Stopwatch]::StartNew()
$r = Run-Queue "$work\ref.ckpt" @() 0 "$work\ref.log"
$ref = Summary (Get-Content "$work\ref.log" -Raw)
if (-not $ref) { throw "reference run produced no summary ($r)" }
$refKey = Key $ref
$refSec = $sw.Elapsed.TotalSeconds
Write-Host ("   {0}  ({1:N1} s)" -f $refKey, $refSec)

$rng = New-Object System.Random $Seed
$state = "$work\run.ckpt"
$kinds = 'hard', 'hard-during-write', 'clean'
$round = 0; $resumedInflight = 0; $final = $null
# Checkpoint audit: every periodic checkpoint must hold the state of every running stub ("unsaved=0", in flight = min(threads, pending)),
# and so must the last checkpoint that survived a kill.
$totalStubs = (Select-String -Path $man -Pattern '^\d+ ' | Measure-Object).Count
$auditN = 0; $auditBad = 0
function Audit-Round([string]$txt, [string]$stateFile) {
  foreach ($m in [regex]::Matches($txt, '\[Checkpoint\] #\d+ -> (\d+)/(\d+) stubs completed, (\d+) in flight, unsaved=(\d+)')) {
    $script:auditN++
    $c = [int]$m.Groups[1].Value; $t = [int]$m.Groups[2].Value; $f = [int]$m.Groups[3].Value; $u = [int]$m.Groups[4].Value
    if ($u -ne 0 -or $f -lt ([math]::Min($Threads, $t - $c) - 1)) { $script:auditBad++; Write-Host "   AUDIT: checkpoint with $f in flight, unsaved=$u (completed $c/$t)" }
  }
  if (Test-Path $stateFile) {
    $st = Get-Content $stateFile -Raw
    if ($st -match 'HEADER [^\r\n]* completed=(\d+)') {
      $infl = ([regex]::Matches($st, '(?m)^INFL ')).Count
      $need = [math]::Min($Threads, $totalStubs - [int]$Matches[1]) - 1
      if ($infl -lt $need) { $script:auditBad++; Write-Host "   AUDIT: surviving checkpoint holds $infl in-flight stubs, completed $($Matches[1])/$totalStubs" }
    }
  }
}
Write-Host "== interrupted run"
while ($true) {
  $round++
  $kind = $kinds[($round - 1) % 3]
  $log = "$work\run_$round.log"
  if ($round -gt $Rounds) { $kind = 'finish' }
  switch ($kind) {
    'hard'              { $res = Run-Queue $state @() ([math]::Max(2.5, $rng.NextDouble() * $refSec * 0.6)) $log }
    'hard-during-write' { $res = Run-Queue $state @('--write-delay-ms', '60') ([math]::Max(2.5, $rng.NextDouble() * $refSec * 0.6)) $log }
    'clean'             { $res = Run-Queue $state @('--stop-after-sec', ([string][math]::Max(2.5, $rng.NextDouble() * $refSec * 0.6))) 0 $log }
    default             { $res = Run-Queue $state @() 0 $log }
  }
  $txt = Get-Content $log -Raw
  if ($txt -match 'inflight=(\d+) \| pending') { $resumedInflight += [int]$Matches[1]; $inf = $Matches[1] } else { $inf = '?' }
  $s = Summary $txt
  Audit-Round $txt $state
  Write-Host ("   round {0,2} {1,-18} -> {2,-9} resumed_inflight_stubs={3} {4}" -f $round, $kind, $res, $inf, $(if ($s) { ($s -replace '\|.*xor','... xor').Substring(0, [math]::Min(60, $s.Length)) } else { '' }))
  if ($res -eq 'exit0') { $final = $s; break }
  if ($round -gt $Rounds + 5) { throw 'did not complete' }
}
$finKey = Key $final
Write-Host "   final: $finKey"
Write-Host "   reference: $refKey"
Write-Host "   total in-flight stubs resumed across rounds: $resumedInflight"
Write-Host "   checkpoint audit: $auditN periodic checkpoints checked, $auditBad without every running stub"
if ($auditBad -gt 0) { Write-Host "FAIL: checkpoints without the state of every running stub"; exit 1 }
if ($RequireInflight -and $resumedInflight -eq 0) { Write-Host "FAIL: no in-flight stub state was resumed (stubs too small / checkpoint too rare)"; exit 1 }
if ($finKey -eq $refKey) { Write-Host "PASS resume_kill order $Order K=$K"; exit 0 } else { Write-Host "FAIL resume_kill order $Order K=$K"; exit 1 }
