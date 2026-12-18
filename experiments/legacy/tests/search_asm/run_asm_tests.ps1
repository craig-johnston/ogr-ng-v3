# ogr_search_asm test suite (Windows, PowerShell). Below-normal priority, at most 4 threads, CPU only.
#   known       found / shortest length / digest of orders 14 and 15 equal the ones ogr_search reports (same rulers, same hash)
#   cores       generic, sse2, sse2-lzcnt (if the CPU has it) and auto give identical nodes, found and digest
#   golden20    the 20 golden stubs of orders 25..29: raw nodes 499,119,934 in total (continue after every solution)
#   ranges      three ranges of order 14 + --merge == the whole space; --manifest of the same stubs gives the same nodes
#   mismatch    a checkpoint made for another selection is refused
#   resume      hard kills + resume == uninterrupted run (nodes, found, digest)
#   ctrlc       Ctrl+Break -> exit 130 with in-flight stub states saved -> resume == uninterrupted run
#   stopfile    STOP file -> exit 130 -> resume
#   big (-Full) order 17 depth 2: 69,310,147,906 nodes (several minutes)
# Needs tools\ogr_search_asm built and the seed table: -Choose16 FILE (or -Cache DIR holding choose16.bin / ogr_v31_b16.tables).
param(
  [string]$Cache = '',
  [string]$Choose16 = '',
  [switch]$Full,
  [int]$Threads = 4,
  [string[]]$Only = @(),
  [string]$Work = '',
  [string]$AsmExe = '',
  [string]$RangesExe = '',
  [string]$SearchExe = ''
)
$ErrorActionPreference = 'Stop'
$Only = @($Only | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$S = if ($AsmExe) { $AsmExe } else { Join-Path $root 'tools\ogr_search_asm\bin\ogr_search_asm.exe' }
$R = if ($RangesExe) { $RangesExe } else { Join-Path $root 'tools\ogr_ranges\bin\ogr_ranges.exe' }
$OS = if ($SearchExe) { $SearchExe } else { Join-Path $root 'tools\ogr_search\bin\ogr_search.exe' }
if (-not (Test-Path $S)) { throw 'build tools\ogr_search_asm first' }
if (-not $Work) { $Work = Join-Path $root 'build\search_asm_tests' }
New-Item -ItemType Directory -Force $Work | Out-Null
$Work = (Resolve-Path $Work).Path
if ($Threads -gt 4) { $Threads = 4 }
$seedArgs = @()
if ($Choose16) { $seedArgs = @('--choose16', $Choose16) } elseif ($Cache) { $seedArgs = @('--cache-dir', $Cache) }
$fail = 0

function Result([string]$text) {
  $m = [regex]::Matches($text, 'RESULT engine=asm[^\r\n]*')
  if ($m.Count -eq 0) { return $null }
  $h = @{}
  foreach ($kv in [regex]::Matches($m[$m.Count - 1].Value, '(\w+)=(\S+)')) { $h[$kv.Groups[1].Value] = $kv.Groups[2].Value }
  $h
}
function Key($h) { "nodes=$($h.stub_nodes) found=$($h.found) L=$($h.first_len) digest=$($h.digest) completed=$($h.completed)/$($h.stubs)" }
function Run-Search([string[]]$a, [double]$killAfter = 0) {
  $log = Join-Path $Work ("run_{0}.log" -f [guid]::NewGuid().ToString('N').Substring(0, 8))
  $args2 = $seedArgs + @('--threads', $Threads) + $a
  $p = Start-Process -FilePath $S -ArgumentList $args2 -PassThru -NoNewWindow -RedirectStandardOutput $log -RedirectStandardError "$log.err"
  $null = $p.Handle
  if ($killAfter -gt 0) {
    if (-not $p.WaitForExit([int]($killAfter * 1000))) { Stop-Process -Id $p.Id -Force; $p.WaitForExit(); return @{ code = 'killed'; text = (Get-Content $log -Raw) } }
  } else { $p.WaitForExit() }
  @{ code = $p.ExitCode; text = ((Get-Content $log -Raw) + (Get-Content "$log.err" -Raw)) }
}
function Run-Search2([string]$exe, [string[]]$a) {   # another tool with the same cache arguments
  $log = Join-Path $Work ("run_{0}.log" -f [guid]::NewGuid().ToString('N').Substring(0, 8))
  $p = Start-Process -FilePath $exe -ArgumentList ($seedArgs + @('--threads', $Threads) + $a) -PassThru -NoNewWindow -RedirectStandardOutput $log -RedirectStandardError "$log.err"
  $null = $p.Handle; $p.WaitForExit()
  @{ code = $p.ExitCode; text = ((Get-Content $log -Raw) + (Get-Content "$log.err" -Raw)) }
}
function Step([string]$name, [scriptblock]$body) {
  if ($Only.Count -and ($Only -notcontains $name)) { return }
  Write-Host "== $name"
  $t0 = Get-Date
  try { $ok = & $body } catch { Write-Host "   exception: $_"; $ok = $false }
  if ($ok) { Write-Host ("   PASS {0} ({1:N0} s)" -f $name, ((Get-Date) - $t0).TotalSeconds) } else { Write-Host "   FAIL $name"; $script:fail++ }
}
function Same($a, $b) { $a -and $b -and $a.stub_nodes -eq $b.stub_nodes -and $a.found -eq $b.found -and $a.first_len -eq $b.first_len -and $a.digest -eq $b.digest }

# found / shortest length / digest of the complete order (identical for every engine and cut)
$known = @{ 14 = @('1', '127', '0x26351547372F4DEB'); 15 = @('1', '151', '0x2CD45235C618FF9D'); 16 = @('1', '177', '0xC8E4794B2D2FB47D') }

Step 'known' {
  $ok = $true
  foreach ($o in 14, 15) {
    $k = $known[$o]
    $r = Run-Search @('--order', $o, '--depth', 2, '--quiet'); $h = Result $r.text
    $good = $h -and $h.found -eq $k[0] -and $h.first_len -eq $k[1] -and $h.digest -eq $k[2]
    Write-Host ("   order {0}: {1} {2}" -f $o, (Key $h), $(if ($good) { 'ok' } else { 'MISMATCH' }))
    $ok = $ok -and $good
  }
  $ok
}

Step 'cores' {
  $ref = $null; $ok = $true
  foreach ($c in 'generic', 'sse2', 'sse2-lzcnt', 'auto') {
    $r = Run-Search @('--order', 14, '--depth', 2, '--core', $c, '--quiet'); $h = Result $r.text
    if ($c -eq 'sse2-lzcnt' -and $r.text -match 'no LZCNT') { Write-Host '   sse2-lzcnt: CPU without LZCNT, refused (ok)'; continue }
    if (-not $ref) { $ref = $h }
    $good = Same $ref $h
    Write-Host ("   {0,-11} {1} {2}" -f $c, (Key $h), $(if ($good) { 'ok' } else { 'MISMATCH' }))
    $ok = $ok -and $good
  }
  $ok
}

Step 'golden20' {
  # the 20 golden stubs (orders 25, 27, 28, 29); expected raw nodes per order, found, shortest length
  $g = @{
    25 = @('1-2-4-5-8-10-14', '2-7-22-5-14-4-64-37', '12-17-10-33-19-55-11');
    27 = @('3-12-26-25-29-2-9-36', '8-47-19-11-2-4-1-9', '1-2-4-5-8-10-14-21', '5-12-11-8-16-10-44-30');
    28 = @('3-12-26-25-29-2-9-36-10', '3-12-26-25-29-2-9-36-13', '1-2-4-5-8-10-14-21-28', '4-9-15-22-7-31-18-12-40', '1-2-4-5-8-10-14-21-28-33');
    29 = @('7-4-20-12-10-47-21-23-6-52', '7-4-20-12-10-47-21-23-6-52-18', '7-4-20-12-10-47-21-23-6-55', '7-4-20-12-10-47-21-23-6-56', '1-2-4-5-8-10-14-21-28', '1-2-4-5-8-10-14-21-28-33', '3-12-26-25-29-2-9-36-10-18', '4-9-15-22-7-31-18-12-40-25')
  }
  $exp = @{ 25 = @('44813692', '1', '480'); 27 = @('377047260', '1', '553'); 28 = @('52783458', '1', '585'); 29 = @('24475524', '2', '623') }
  $ok = $true; $total = 0
  foreach ($o in 25, 27, 28, 29) {
    $mf = "$Work\golden_$o.txt"
    $lines = @(); $i = 1
    foreach ($sd in $g[$o]) { $lines += "$i $o/$sd 0"; ++$i }
    Set-Content -Path $mf -Value $lines
    $r = Run-Search @('--manifest', $mf, '--allow-overlap', '--quiet'); $h = Result $r.text
    $good = $h -and $h.stub_nodes -eq $exp[$o][0] -and $h.found -eq $exp[$o][1] -and $h.first_len -eq $exp[$o][2]
    Write-Host ("   order {0}: {1} {2}" -f $o, (Key $h), $(if ($good) { 'ok' } else { 'MISMATCH' }))
    $ok = $ok -and $good; if ($h) { $total += [uint64]$h.stub_nodes }
  }
  Write-Host ("   total {0:N0} (expected 499,119,934)" -f $total)
  $ok -and $total -eq 499119934
}

Step 'ranges' {
  if (-not (Test-Path $R)) { Write-Host '   needs tools\ogr_ranges'; return $false }
  $rf = "$Work\r14.txt"
  & $R split --order 14 --depth 3 --parts 3 --out $rf | Out-Null
  $files = @(); $stubs = 0
  foreach ($id in 'R0001', 'R0002', 'R0003') {
    $o = "$Work\r14_$id.out"; $files += $o
    $r = Run-Search @('--order', 14, '--ranges', $rf, '--range', $id, '--out', $o, '--quiet'); $h = Result $r.text; $stubs += [int]$h.stubs
  }
  $m = (& $S --merge @files) | Out-String
  Write-Host "   merged: $($m.Trim())"
  $r = Run-Search @('--order', 14, '--depth', 3, '--quiet', '--write-manifest', "$Work\r14_d3.txt"); $whole = Result $r.text
  $r = Run-Search @('--manifest', "$Work\r14_d3.txt", '--quiet'); $viaMan = Result $r.text
  $ok = ($stubs -eq 16361) -and $m -match "stub_nodes=$($whole.stub_nodes) found=1 first_len=127 digest=0x26351547372F4DEB" -and (Same $whole $viaMan)
  $r = Run-Search @('--order', 14, '--from', '3-1-6', '--to', '6-3-4', '--quiet'); $h = Result $r.text
  $ok -and ($h.stubs -eq '3281')
}

Add-Type -TypeDefinition @"
public static class Crc32Util {
  static uint[] t;
  static Crc32Util() { t = new uint[256]; for (uint i = 0; i < 256; i++) { uint c = i; for (int k = 0; k < 8; k++) c = (c & 1) != 0 ? (c >> 1) ^ 0xEDB88320u : c >> 1; t[i] = c; } }
  public static uint Of(byte[] d) { uint c = 0xFFFFFFFF; for (int i = 0; i < d.Length; i++) c = t[(c ^ d[i]) & 0xFF] ^ (c >> 8); return ~c; }
}
"@
function Rewrite-Out([string]$src, [string]$dst, [scriptblock]$edit) {
  $txt = [IO.File]::ReadAllText($src); $p = $txt.LastIndexOf('FOOTER_CRC32 ')
  $lines = @($txt.Substring(0, $p) -split "`n" | Where-Object { $_ -ne '' })
  $new = @(& $edit $lines)
  $b = (($new -join "`n") + "`n"); $crc = [Crc32Util]::Of([Text.Encoding]::ASCII.GetBytes($b))
  [IO.File]::WriteAllText($dst, $b + ('FOOTER_CRC32 0x{0:X8}' -f $crc) + "`n", [Text.Encoding]::ASCII)
}
function Merge([string[]]$files, [string]$exe = $S) {
  $log = Join-Path $Work ("merge_{0}.log" -f [guid]::NewGuid().ToString('N').Substring(0, 8))
  $p = Start-Process -FilePath $exe -ArgumentList (@('--merge') + ($files | ForEach-Object { "`"$_`"" })) -PassThru -NoNewWindow -RedirectStandardOutput $log -RedirectStandardError "$log.err"
  $null = $p.Handle; $p.WaitForExit()
  @{ code = $p.ExitCode; text = ((Get-Content $log -Raw) + (Get-Content "$log.err" -Raw)) }
}
function Gate([bool]$cond, [string]$what) { if (-not $cond) { Write-Host "   FAIL: $what" }; $cond }

Step 'merge-guards' {
  if (-not (Test-Path $R)) { Write-Host '   needs tools\ogr_ranges'; return $false }
  $ok = $true
  $rf = "$Work\g14.txt"
  & $R split --order 14 --depth 3 --parts 3 --out $rf | Out-Null
  $o = @()
  foreach ($id in 'R0001', 'R0002', 'R0003') { $f = "$Work\g14_$id.out"; $null = Run-Search @('--order', 14, '--ranges', $rf, '--range', $id, '--out', $f, '--quiet'); $o += $f }
  $m = Merge $o
  $ok = (Gate ($m.code -eq 0 -and $m.text -match 'found=1 first_len=127 digest=0x26351547372F4DEB') 'disjoint ranges merge') -and $ok
  $m = Merge @($o[0], $o[0]);        $ok = (Gate ($m.code -eq 3 -and $m.text -match 'overlap' -and $m.text -notmatch 'RESULT') 'the same file twice is refused') -and $ok
  $m = Merge ($o + $o[2]);           $ok = (Gate ($m.code -eq 3 -and $m.text -notmatch 'RESULT') 'a range merged twice among others is refused') -and $ok
  $null = Run-Search @('--order', 14, '--depth', 2, '--out', "$Work\g14_d2.out", '--quiet')
  $m = Merge @("$Work\g14_d2.out", $o[0]); $ok = (Gate ($m.code -eq 3 -and $m.text -match 'ancestor') 'ancestor/descendant stubs are refused') -and $ok
  $null = Run-Search @('--order', 13, '--depth', 2, '--out', "$Work\g13.out", '--quiet')
  $m = Merge @("$Work\g13.out", $o[0]);    $ok = (Gate ($m.code -eq 3 -and $m.text -match 'different orders') 'different orders are refused') -and $ok
  # files of an older version (no PFX lines): coverage cannot be verified, so only a warning
  Rewrite-Out $o[0] "$Work\g14_old.out" { param($l) $l | Where-Object { $_ -notmatch '^(CANON|ORDER|PFX) ' } }
  $m = Merge @("$Work\g14_old.out", $o[1], $o[2])
  $ok = (Gate ($m.code -eq 0 -and $m.text -match 'warning' -and $m.text -match 'RESULT merged') 'old-format file: warning, still merged') -and $ok
  # another profile: a different tag in a record, and a result file of ogr_search (B16 protocol CRC)
  Rewrite-Out $o[0] "$Work\g14_x.out" { param($l) $l | ForEach-Object { $_ -replace '0x434A3141', '0x5700AEB3' } }
  $m = Merge @("$Work\g14_x.out", $o[1]); $ok = (Gate ($m.code -eq 3 -and $m.text -match 'another engine/profile') 'a file of another profile is refused') -and $ok
  if (Test-Path $OS) {
    $f = "$Work\g14_search.out"
    $null = Run-Search2 $OS @('--order', 14, '--ranges', $rf, '--range', 'R0001', '--out', $f, '--quiet')
    $m = Merge @($f, $o[1]); $ok = (Gate ($m.code -eq 3 -and $m.text -match 'another engine/profile') 'asm merge refuses an ogr_search file') -and $ok
    $m = Merge @($f, $o[0]) $OS; $ok = (Gate ($m.code -eq 3 -and $m.text -match 'profile') 'ogr_search merge refuses an ogr_search + asm file mix') -and $ok
  } else { Write-Host '   (ogr_search not built: cross-engine cases skipped)' }
  $ok
}

Step 'mismatch' {
  $ck = "$Work\mismatch.ck"; Remove-Item "$ck*" -Force -ErrorAction SilentlyContinue
  $null = Run-Search @('--order', 14, '--depth', 1, '--checkpoint', $ck, '--quiet')
  $r = Run-Search @('--order', 14, '--depth', 2, '--checkpoint', $ck, '--quiet')
  $ok = $r.code -ne 0 -and $r.text -match 'another selection'
  $r = Run-Search @('--order', 14, '--depth', 2, '--checkpoint', $ck, '--fresh', '--quiet'); $ok -and $r.code -eq 0
}

# reference result of the interruption tests (uninterrupted run, same cut)
$script:base = $null
function Baseline { if (-not $script:base) { $r = Run-Search @('--order', 15, '--depth', 1, '--quiet'); $script:base = Result $r.text }; $script:base }

function Interrupt-Test([string]$kind) {
  $b = Baseline
  Write-Host "   uninterrupted: $(Key $b)  wall $($b.wall_sec) s"
  $ck = "$Work\int_$kind.ck"; Remove-Item "$ck*" -Force -ErrorAction SilentlyContinue
  $a = @('--order', 15, '--depth', 1, '--checkpoint', $ck, '--checkpoint-sec', 1, '--quiet')
  $log = "$Work\int_$kind.log"
  if ($kind -eq 'ctrlc') {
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
  // Starts the exe in its own process group (stdout/stderr to `log`), sends CTRL_BREAK after `ms`, returns the exit code (-1: timeout).
  public static int Run(string exe, string args, string log, int ms, int waitMs) {
    SA sa = new SA(); sa.n = Marshal.SizeOf(typeof(SA)); sa.inh = 1;
    IntPtr h = CreateFileW(log, 0x40000000, 3, ref sa, 2, 0x80, IntPtr.Zero);
    SI si = new SI(); si.cb = Marshal.SizeOf(typeof(SI)); si.fl = 0x100; si.hin = IntPtr.Zero; si.hout = h; si.herr = h;
    PI pi;
    if (!CreateProcessW(null, "\"" + exe + "\" " + args, IntPtr.Zero, IntPtr.Zero, true, 0x200, IntPtr.Zero, null, ref si, out pi)) return -2;
    System.Threading.Thread.Sleep(ms);
    GenerateConsoleCtrlEvent(1, (uint)pi.pid);
    uint w = WaitForSingleObject(pi.hp, (uint)waitMs);
    uint code; GetExitCodeProcess(pi.hp, out code);
    if (w != 0) { TerminateProcess(pi.hp, 99); return -1; }
    return (int)code;
  }
}
"@
    $argStr = ($seedArgs + @('--threads', $Threads) + ($a | ForEach-Object { if ($_ -match '\s') { "`"$_`"" } else { "$_" } })) -join ' '
    $code = [CtrlBreak]::Run($S, $argStr, $log, 2500, 30000)
    $txt = Get-Content $log -Raw
  } else {
    $p = Start-Process -FilePath $S -ArgumentList ($seedArgs + @('--threads', $Threads) + $a) -PassThru -NoNewWindow -RedirectStandardOutput $log -RedirectStandardError "$log.err"
    $null = $p.Handle
    Start-Sleep -Milliseconds 2500
    New-Item -ItemType File "$ck.stop" | Out-Null
    $null = $p.WaitForExit(30000); $code = $p.ExitCode; $txt = Get-Content $log -Raw
  }
  $h = Result $txt
  Write-Host "   ${kind}: exit code $code, $(if ($h) { "status=$($h.status) completed=$($h.completed)/$($h.stubs)" } else { 'no result line' })"
  $ok = ($code -eq 130) -and $h -and $h.status -eq 'interrupted' -and ([int]$h.completed -lt [int]$h.stubs)
  $infl = (Select-String -Path $ck -Pattern '^INFL ' -ErrorAction SilentlyContinue | Measure-Object).Count
  Write-Host "   in-flight stub states saved: $infl"
  $ok = $ok -and ($infl -gt 0)
  $r = Run-Search $a
  $h = Result $r.text
  Write-Host "   resumed: $(if ($r.text -match 'resumed from checkpoint[^\r\n]*') { $Matches[0] }) -> $(Key $h)"
  [bool]($ok -and (Same $b $h) -and $r.code -eq 0)
}
Step 'ctrlc' { Interrupt-Test 'ctrlc' }
Step 'stopfile' { Interrupt-Test 'stopfile' }

Step 'resume' {
  $b = Baseline
  $ck = "$Work\kill.ck"; Remove-Item "$ck*" -Force -ErrorAction SilentlyContinue
  $a = @('--order', 15, '--depth', 1, '--checkpoint', $ck, '--checkpoint-sec', 1, '--quiet')
  $rng = New-Object System.Random 7
  for ($i = 0; $i -lt 5; ++$i) {
    $r = Run-Search $a (1.5 + $rng.NextDouble() * 2)
    Write-Host "   round $($i + 1): $($r.code)"
    if ($r.code -eq 0) { break }
  }
  $r = Run-Search $a
  $h = Result $r.text
  Write-Host "   resumed: $(if ($r.text -match 'resumed from checkpoint[^\r\n]*') { $Matches[0] }) -> $(Key $h)"
  (Same $b $h) -and $r.code -eq 0
}

if ($Full) {
  Step 'big' {
    $r = Run-Search @('--order', 17, '--depth', 2, '--quiet'); $h = Result $r.text
    Write-Host "   $(Key $h)"
    $h -and $h.stub_nodes -eq '69310147906' -and $h.found -eq '1' -and $h.first_len -eq '199' -and $h.digest -eq '0xB3BC73A6F04D4567'
  }
}

if ($fail -eq 0) { Write-Host 'ALL PASS'; exit 0 } else { Write-Host "$fail step(s) FAILED"; exit 1 }
