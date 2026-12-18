# ogr_bench CPU test suite (Windows, PowerShell). Runs at below-normal priority (the tool's default) with at most 4 threads. No GPU needed.
#   stubs     built-in stub set: 282 stubs, heaviest first, equal to the gap-sum<=15 subset of `ogr_search --order 21 --depth 3`
#   verify    --verify-only passes for every engine in the build
#   inject    a failing golden check -> exit 3, no rate in the JSON
#   timed10   --seconds 10: window 10.0x s, warm-up and startup excluded, no stub finished, JSON valid, output sections (1)/(2)/(3)
#             and the JSON `estimates` object (survey constants, pruning labels, machine-time arithmetic)
#   estimates one engine only (other side not shown), --ratio / --ratio-order / --passes, override marked
#   sampling  unmeetable sample deadline (test hook): `sampling_incomplete`, status error, no rate
#   asmfail   make_state failure of the flege-asm engine (test hook): error, no rate, run ends early
#   timed60   --seconds 60 (skipped with -Quick)
#   cold      table cache built from choose16.bin inside the run: tables_sec is large, window_sec is still the requested window
#   ctrlc     Ctrl+Break (the console event Ctrl+C maps to) in the middle of the window: clean exit 130, JSON says interrupted
#   jsonout   --json - : stdout is exactly one JSON document
# Needs tools\ogr_bench built (tools\ogr_bench\build.cmd), a table cache directory (-Cache) and, for the cold test, -Choose16 FILE
# (or choose16.bin inside -Cache).
param(
  [string]$Cache = '',
  [string]$Choose16 = '',
  [switch]$Quick,
  [int]$Threads = 4,
  [string[]]$Only = @(),
  [string]$Work = ''
)
$ErrorActionPreference = 'Stop'
$Only = @($Only | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$B = Join-Path $root 'tools\ogr_bench\bin\ogr_bench.exe'
if (-not (Test-Path $B)) { throw 'build tools\ogr_bench first (tools\ogr_bench\build.cmd)' }
if (-not $Cache) { $Cache = Join-Path $root 'build\cache' }
if (-not $Work) { $Work = Join-Path $root 'build\bench_tests' }
New-Item -ItemType Directory -Force $Work | Out-Null
$Work = (Resolve-Path $Work).Path
if ($Threads -gt 4) { $Threads = 4 }
if (-not $Choose16 -and (Test-Path (Join-Path $Cache 'choose16.bin'))) { $Choose16 = Join-Path $Cache 'choose16.bin' }
$fail = 0

function Step([string]$name, [scriptblock]$body) {
  if ($Only.Count -and $Only -notcontains $name) { return }
  Write-Host "== $name"
  $ok = $false
  try { $ok = [bool](& $body) } catch { Write-Host "   EXCEPTION: $_" }
  Write-Host ("   {0}" -f $(if ($ok) { 'PASS' } else { 'FAIL' }))
  if (-not $ok) { $script:fail++ }
}

function Run-Bench([string[]]$a, [string]$tag) {
  $o = Join-Path $Work "$tag.out"; $e = Join-Path $Work "$tag.err"
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $p = Start-Process -FilePath $B -ArgumentList $a -PassThru -NoNewWindow -RedirectStandardOutput $o -RedirectStandardError $e
  $null = $p.Handle
  $p.WaitForExit()
  $sw.Stop()
  @{ code = $p.ExitCode; out = (Get-Content $o -Raw); err = (Get-Content $e -Raw); wall = $sw.Elapsed.TotalSeconds }
}
function Common([string[]]$a) { @('--cache-dir', $Cache, '--threads', $Threads) + $a }
function Json([string]$path) { Get-Content $path -Raw | ConvertFrom-Json }

Add-Type -ErrorAction SilentlyContinue @"
using System; using System.Runtime.InteropServices;
public static class CtrlBreak {
  [StructLayout(LayoutKind.Sequential)] struct SI { public int cb; public IntPtr r, d, t; public int x, y, xs, ys, xc, yc, fa, fl; public short sw, cb2; public IntPtr r2, hin, hout, herr; }
  [StructLayout(LayoutKind.Sequential)] struct PI { public IntPtr hp, ht; public int pid, tid; }
  [StructLayout(LayoutKind.Sequential)] struct SA { public int n; public IntPtr d; public int inh; }
  [DllImport("kernel32.dll", SetLastError=true, CharSet=CharSet.Unicode)] static extern bool CreateProcessW(string app, string cmd, IntPtr pa, IntPtr ta, bool inh, uint fl, IntPtr env, string dir, ref SI si, out PI pi);
  [DllImport("kernel32.dll", SetLastError=true, CharSet=CharSet.Unicode)] static extern IntPtr CreateFileW(string n, uint acc, uint share, ref SA sa, uint disp, uint fl, IntPtr t);
  [DllImport("kernel32.dll")] static extern bool GenerateConsoleCtrlEvent(uint ev, uint pid);
  [DllImport("kernel32.dll")] static extern uint WaitForSingleObject(IntPtr h, uint ms);
  [DllImport("kernel32.dll")] static extern bool GetExitCodeProcess(IntPtr h, out uint c);
  [DllImport("kernel32.dll")] static extern bool TerminateProcess(IntPtr h, uint c);
  // Starts the exe in its own process group (stdout/stderr to `log`), sends CTRL_BREAK after `ms`, returns the exit code (-1: no exit within waitMs). exitMs = time from the event to the exit.
  public static int Run(string exe, string args, string log, int ms, int waitMs, out int exitMs) {
    exitMs = -1;
    SA sa = new SA(); sa.n = Marshal.SizeOf(typeof(SA)); sa.inh = 1;
    IntPtr h = CreateFileW(log, 0x40000000, 3, ref sa, 2, 0x80, IntPtr.Zero);
    SI si = new SI(); si.cb = Marshal.SizeOf(typeof(SI)); si.fl = 0x100; si.hin = IntPtr.Zero; si.hout = h; si.herr = h;
    PI pi;
    if (!CreateProcessW(null, "\"" + exe + "\" " + args, IntPtr.Zero, IntPtr.Zero, true, 0x200, IntPtr.Zero, null, ref si, out pi)) return -2;
    System.Threading.Thread.Sleep(ms);
    var sw = System.Diagnostics.Stopwatch.StartNew();
    GenerateConsoleCtrlEvent(1, (uint)pi.pid);
    uint w = WaitForSingleObject(pi.hp, (uint)waitMs);
    exitMs = (int)sw.ElapsedMilliseconds;
    uint code; GetExitCodeProcess(pi.hp, out code);
    if (w != 0) { TerminateProcess(pi.hp, 99); return -1; }
    return (int)code;
  }
}
"@

Step 'stubs' {
  $r = Run-Bench @('--list-stubs') 'stubs'
  $lines = @($r.out -split "`r?`n" | Where-Object { $_ -and $_ -notmatch '^#' })
  Write-Host "   $($lines.Count) stubs, first: $($lines[0]), last: $($lines[-1])"
  $ok = ($r.code -eq 0) -and ($lines.Count -eq 282)
  $sums = $lines | ForEach-Object { $d = ($_ -split ' ')[1] -replace '^21/', ''; ($d -split '-' | ForEach-Object { [int]$_ } | Measure-Object -Sum).Sum }
  $ok = $ok -and (($sums | Measure-Object -Maximum).Maximum -le 15) -and ((@($sums) -join ',') -eq ((@($sums) | Sort-Object) -join ','))
  $S = Join-Path $root 'tools\ogr_search\bin\ogr_search.exe'
  if (Test-Path $S) {   # independent enumeration: every legal depth-3 stub of order 21 with gap sum <= 15
    $m = Join-Path $Work 'o21d3.txt'
    & $S --order 21 --depth 3 --write-manifest $m --list | Out-Null
    $ref = Get-Content $m | Where-Object { $_ -notmatch '^#' } | ForEach-Object { ($_ -split ' ')[1] } | Where-Object { (($_ -replace '^21/', '') -split '-' | ForEach-Object { [int]$_ } | Measure-Object -Sum).Sum -le 15 }
    $mine = $lines | ForEach-Object { ($_ -split ' ')[1] }
    $same = (@($ref | Sort-Object) -join ' ') -eq (@($mine | Sort-Object) -join ' ')
    Write-Host "   equal to the gap-sum<=15 subset of ogr_search --order 21 --depth 3 ($(@($ref).Count) stubs): $same"
    $ok = $ok -and $same
  } else { Write-Host '   (tools\ogr_search not built: cross-check skipped)' }
  $ok
}

Step 'verify' {
  $r = Run-Bench (Common @('--verify-only', '--engine', 'all')) 'verify'
  $r.out -split "`r?`n" | Where-Object { $_ -match 'verify:|golden-20|engine ' } | ForEach-Object { Write-Host "   $_" }
  $n = ([regex]::Matches($r.out, 'verify: PASS')).Count
  ($r.code -eq 0) -and ($n -ge 1) -and ($r.out -notmatch 'verify: FAIL')
}

Step 'inject' {
  $j = Join-Path $Work 'inject.json'
  $r = Run-Bench (Common @('--engine', 'v31-cpu', '--seconds', '3', '--warmup', '1', '--inject-verify-failure', '--json', $j)) 'inject'
  $d = Json $j
  $e = $d.engines[0]
  Write-Host "   exit $($r.code), status $($e.status), rate field present: $($null -ne $e.nodes_per_sec)"
  ($r.code -eq 3) -and ($e.status -eq 'verify_failed') -and ($null -eq $e.nodes_per_sec) -and ($r.out -match 'VERIFY FAILED') -and ($r.out -notmatch 'warm-up [0-9.]+ s excluded')
}

function Check-Timed($e, [double]$secs) {
  $okw = ($e.window_sec -ge $secs) -and ($e.window_sec -lt $secs + 0.6)
  $okr = [math]::Abs($e.nodes_per_sec - $e.nodes / $e.window_sec) / $e.nodes_per_sec -lt 1e-6
  Write-Host ("   {0}: window {1:N3} s warm-up {2:N2} s nodes {3:N0} rate {4:N1} Mn/s tables {5:N3} s completed stubs {6}" -f $e.engine, $e.window_sec, $e.warmup_sec, $e.nodes, ($e.nodes_per_sec / 1e6), $e.tables_sec, $e.stubs_completed)
  ($e.status -eq 'ok') -and $okw -and $okr -and ($e.nodes -gt 0) -and ($e.warmup_sec -ge 2.9) -and ($e.stubs_completed -eq 0) -and ($e.verify.pass -eq $true)
}

# Output sections (1) MEASURED, (2) FLEGE-EQUIVALENT ESTIMATE, (3) PROJECT-SIZE ESTIMATE and the JSON `estimates` object of a full run.
function Check-Sections([string]$text, $d) {
  $t = @('(1) MEASURED', '(2) FLEGE-EQUIVALENT ESTIMATE', '(3) PROJECT-SIZE ESTIMATE', 'different quantities', 'OGR-28', 'OGR-29', 'OGR-30', 'ESTIMATE', 'survey, fixed-size complete-design, 1 Exa = 1e18 nodes, single pass', 'Passes: 2')
  $ok = $true
  foreach ($s in $t) { if (-not $text.Contains($s)) { Write-Host "   output lacks: $s"; $ok = $false } }
  $est = $d.estimates
  if (-not $est -or -not $est.basis) { Write-Host '   JSON lacks estimates.basis'; return $false }
  $fe = $est.flege_equivalent; $ps = $est.project_size
  $ok = $ok -and ($fe.ratio_order -eq 29) -and ($fe.ratio -eq 7.08) -and ($fe.ratio_overridden -eq $false) -and ($fe.ratio_bracket_low -eq 6.64) -and ($fe.ratio_bracket_high -eq 7.54)
  $ok = $ok -and ($ps.passes -eq 2) -and ($ps.source -match 'survey') -and (@($ps.orders).Count -eq 3) -and (@($fe.context_ratios).Count -ge 8)
  $o = @{}; foreach ($x in $ps.orders) { $o[[int]$x.order] = $x }
  $ok = $ok -and ($o[28].flege.exa_single_pass.mid -eq 58.82) -and ($o[28].v31.exa_single_pass.mid -eq 7.154) -and ($o[29].flege.exa_single_pass.low -eq 75.5) -and ($o[29].v31.exa_single_pass.high -eq 12.9)
  $ok = $ok -and ($o[30].flege.exa_single_pass.mid -eq 2275.8) -and ($o[30].v31.exa_single_pass.mid -eq 193.29) -and ([math]::Abs($o[30].v31.exa_all_passes.mid - 386.58) -lt 1e-6)
  foreach ($e in $d.engines) {
    $isf = $e.engine -eq 'flege-asm'
    $ok = $ok -and ($e.pruning -eq $(if ($isf) { 'FLEGE-pruned nodes' } else { 'v3.1-pruned nodes' })) -and ($e.sampling_incomplete -eq $false)
    $side = if ($isf) { 'flege' } else { 'v31' }
    $m = @($o[29].$side.machine_time | Where-Object { $_.engine -eq $e.engine })
    if ($m.Count -ne 1) { Write-Host "   no machine_time for $($e.engine)"; $ok = $false; continue }
    $exp = $o[29].$side.exa_single_pass.mid * 1e18 * 2 / $e.nodes_per_sec
    $ok = $ok -and ([math]::Abs($m[0].seconds.mid - $exp) / $exp -lt 1e-6) -and ([math]::Abs($m[0].cpu_core_years.mid - $m[0].years.mid * $e.threads) / $m[0].cpu_core_years.mid -lt 1e-6)
    if (-not $isf) {
      $q = @($fe.engines | Where-Object { $_.engine -eq $e.engine })
      $ok = $ok -and ($q.Count -eq 1) -and ([math]::Abs($q[0].flege_equivalent_nodes_per_sec - $e.nodes_per_sec * 7.08) / $q[0].flege_equivalent_nodes_per_sec -lt 1e-6)
    }
  }
  Write-Host "   sections and estimates JSON: $ok"
  $ok
}

Step 'timed10' {
  $j = Join-Path $Work 'timed10.json'
  $r = Run-Bench (Common @('--engine', 'all', '--seconds', '10', '--json', $j)) 'timed10'
  $d = Json $j
  $ok = ($r.code -eq 0) -and ($d.schema -eq 2) -and ($d.interrupted -eq $false)
  foreach ($e in $d.engines) { $ok = (Check-Timed $e 10) -and $ok }
  $ok = (Check-Sections $r.out $d) -and $ok
  # startup, verification, warm-up and the ratio sets all take time that the window does not contain
  $sumw = ($d.engines | ForEach-Object { $_.window_sec } | Measure-Object -Sum).Sum
  Write-Host ("   process wall {0:N1} s, sum of windows {1:N1} s" -f $r.wall, $sumw)
  $ok -and ($r.wall -gt $sumw + 3 * @($d.engines).Count)
}

Step 'estimates' {
  # one engine only: only its side is shown; overrides are marked; --passes scales the node totals
  $j = Join-Path $Work 'estimates.json'
  $r = Run-Bench (Common @('--engine', 'v31-cpu', '--seconds', '3', '--warmup', '1', '--no-verify', '--no-ratio', '--ratio-order', '30', '--ratio', '5', '--passes', '3', '--json', $j)) 'estimates'
  $d = Json $j; $fe = $d.estimates.flege_equivalent; $ps = $d.estimates.project_size
  $txt = $r.out
  $ok = ($r.code -eq 0) -and $txt.Contains('OVERRIDE') -and $txt.Contains('FLEGE side not shown') -and $txt.Contains('--engine all') -and $txt.Contains('Passes: 3')
  $ok = $ok -and ($fe.ratio_overridden -eq $true) -and ($fe.ratio -eq 5) -and ($fe.ratio_order -eq 30) -and ($fe.ratio_source -match 'override') -and ($null -eq $fe.ratio_bracket_low)
  $ok = $ok -and ($ps.passes -eq 3) -and ([math]::Abs($ps.orders[0].flege.exa_all_passes.mid - 3 * 58.82) -lt 1e-9) -and (@($ps.orders[0].flege.machine_time).Count -eq 0) -and (@($ps.orders[0].v31.machine_time).Count -eq 1)
  Write-Host "   exit $($r.code), ratio $($fe.ratio) overridden=$($fe.ratio_overridden), passes $($ps.passes)"
  $b = Run-Bench @('--ratio-order', '31', '--list-stubs') 'estimates_bad'
  $ok = $ok -and ($b.code -eq 1)
  $ok
}

Step 'sampling' {
  # a per-worker sample deadline that cannot be met (test hook): the sample is flagged, the run is invalid, no rate is reported
  $j = Join-Path $Work 'sampling.json'
  $r = Run-Bench (Common @('--engine', 'v31-cpu', '--seconds', '3', '--warmup', '1', '--no-verify', '--no-ratio', '--sample-deadline-ms', '0', '--json', $j)) 'sampling'
  $e = (Json $j).engines[0]
  Write-Host "   exit $($r.code), status $($e.status), sampling_incomplete $($e.sampling_incomplete), rate present: $($null -ne $e.nodes_per_sec)"
  ($r.code -eq 2) -and ($e.status -eq 'error') -and ($e.sampling_incomplete -eq $true) -and ($null -eq $e.nodes_per_sec) -and ($r.out -match 'SAMPLING INCOMPLETE')
}

Step 'asmfail' {
  if ((& $B --engine flege-asm --list-stubs 2>&1 | Out-String) -match 'no flege-asm') { Write-Host '   flege-asm not in this build: skipped'; return $true }
  # make_state failing for a stub is an error that fails the run, not a completed stub (test hook)
  $j = Join-Path $Work 'asmfail.json'
  $r = Run-Bench (Common @('--engine', 'flege-asm', '--seconds', '20', '--warmup', '1', '--no-verify', '--no-ratio', '--inject-asm-state-failure', '--json', $j)) 'asmfail'
  $e = (Json $j).engines[0]
  Write-Host "   exit $($r.code), status $($e.status), message '$($e.message)', wall $([math]::Round($r.wall,1)) s"
  ($r.code -eq 2) -and ($e.status -eq 'error') -and ($e.message -match 'make_state') -and ($null -eq $e.nodes_per_sec) -and ($r.wall -lt 15)
}

Step 'timed60' {
  if ($Quick) { Write-Host '   skipped (-Quick)'; return $true }
  $j = Join-Path $Work 'timed60.json'
  $r = Run-Bench (Common @('--engine', 'v31-cpu', '--seconds', '60', '--no-ratio', '--json', $j)) 'timed60'
  $d = Json $j
  ($r.code -eq 0) -and (Check-Timed $d.engines[0] 60)
}

Step 'cold' {
  if (-not $Choose16 -or -not (Test-Path $Choose16)) { Write-Host '   skipped (no choose16.bin: pass -Choose16 FILE)'; return $true }
  $cold = Join-Path $Work 'cache_cold'
  Remove-Item $cold -Recurse -Force -ErrorAction SilentlyContinue
  New-Item -ItemType Directory $cold | Out-Null
  Copy-Item $Choose16 (Join-Path $cold 'choose16.bin')
  $j = Join-Path $Work 'cold.json'
  $r = Run-Bench @('--cache-dir', $cold, '--threads', $Threads, '--engine', 'v31-cpu', '--seconds', '5', '--warmup', '1', '--no-verify', '--no-ratio', '--json', $j) 'cold'
  $e = (Json $j).engines[0]
  $built = Test-Path (Join-Path $cold 'ogr_v31_b16.tables')
  Write-Host ("   tables_sec {0:N1} (cache built: {1}), window {2:N3} s, process wall {3:N1} s" -f $e.tables_sec, $built, $e.window_sec, $r.wall)
  ($r.code -eq 0) -and $built -and ($e.tables_sec -gt 5) -and ($e.window_sec -ge 5) -and ($e.window_sec -lt 5.6) -and ($r.wall -gt $e.tables_sec + 5)
}

Step 'ctrlc' {
  $ok = $true
  foreach ($eng in @('v31-cpu', 'flege-asm')) {
    if ($eng -eq 'flege-asm' -and ((& $B --engine flege-asm --list-stubs 2>&1 | Out-String) -match 'no flege-asm')) { Write-Host '   flege-asm not in this build: skipped'; continue }
    $j = Join-Path $Work "ctrlc_$eng.json"; $log = Join-Path $Work "ctrlc_$eng.log"
    Remove-Item $j -ErrorAction SilentlyContinue
    $args2 = "--cache-dir `"$Cache`" --threads $Threads --engine $eng --seconds 60 --warmup 2 --no-verify --no-ratio --json `"$j`""
    $ms = 0
    $code = [CtrlBreak]::Run($B, $args2, $log, 7000, 30000, [ref]$ms)
    $d = if (Test-Path $j) { Json $j } else { $null }
    Write-Host ("   {0}: exit code {1}, stopped {2} ms after the event, json interrupted={3}, status={4}" -f $eng, $code, $ms, $d.interrupted, $d.engines[0].status)
    $ok = $ok -and ($code -eq 130) -and ($ms -lt 5000) -and ($d.interrupted -eq $true) -and ($d.engines[0].status -eq 'interrupted') -and ((Get-Content $log -Raw) -match 'INTERRUPTED')
  }
  $ok
}

Step 'jsonout' {
  $r = Run-Bench (Common @('--engine', 'v31-cpu', '--seconds', '2', '--warmup', '1', '--no-verify', '--no-ratio', '--json', '-')) 'jsonout'
  $d = $r.out | ConvertFrom-Json
  Write-Host "   stdout parsed as JSON: engines=$(@($d.engines).Count), stderr carries the human text ($($r.err.Length) chars)"
  ($r.code -eq 0) -and ($d.engines[0].status -eq 'ok') -and ($r.err -match 'Summary')
}

Write-Host ''
if ($fail) { Write-Host "TESTS BENCH: $fail step(s) FAILED"; exit 1 } else { Write-Host 'TESTS BENCH: ALL PASS' }
