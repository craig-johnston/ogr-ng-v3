# ogr_search CPU test suite (Windows, PowerShell). Runs at below-normal priority with at most 4 threads.
#   ranges      depth / --from-to / ogr_ranges ranges select the right stubs; --merge of range outputs = the whole space
#   invariance  canonical_nodes identical for depth 1..3 (and the known totals) on orders 14, 15 (-Full: 16)
#   resume      hard kills at random times (and during a checkpoint write) + resume == uninterrupted run
#   ctrlc       Ctrl+Break (the console event Ctrl+C maps to) -> exit 130 with in-flight state saved -> resume == uninterrupted
#   stopfile    STOP file -> exit 130 -> resume
# Needs tools\ogr_search and tools\ogr_ranges built, and a table cache directory (-Cache; built from -Choose16 FILE if missing).
param(
  [string]$Cache = '',
  [string]$Choose16 = '',
  [switch]$Full,
  [int]$Threads = 4,
  [string[]]$Only = @(),
  [string]$Work = '',
  [string]$SearchExe = '',
  [string]$RangesExe = ''
)
$ErrorActionPreference = 'Stop'
$Only = @($Only | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$S = if ($SearchExe) { $SearchExe } else { Join-Path $root 'tools\ogr_search\bin\ogr_search.exe' }
$R = if ($RangesExe) { $RangesExe } else { Join-Path $root 'tools\ogr_ranges\bin\ogr_ranges.exe' }
if (-not (Test-Path $S) -or -not (Test-Path $R)) { throw 'build tools\ogr_search and tools\ogr_ranges first' }
if (-not $Cache) { $Cache = Join-Path $root 'build\cache' }
if ($Choose16 -and -not (Test-Path (Join-Path $Cache 'ogr_v31_b16.tables'))) { New-Item -Force -ItemType Directory $Cache | Out-Null; Copy-Item $Choose16 (Join-Path $Cache 'choose16.bin') -Force }
if (-not $Work) { $Work = Join-Path $root 'build\search_tests' }
New-Item -ItemType Directory -Force $Work | Out-Null
$Work = (Resolve-Path $Work).Path
if ($Threads -gt 4) { $Threads = 4 }
$fail = 0

function Result([string]$text) {
  $m = [regex]::Matches($text, 'RESULT engine=[^\r\n]*')
  if ($m.Count -eq 0) { return $null }
  $line = $m[$m.Count - 1].Value
  $h = @{}
  foreach ($kv in [regex]::Matches($line, '(\w+)=(\S+)')) { $h[$kv.Groups[1].Value] = $kv.Groups[2].Value }
  $h
}
function Key($h) { "canonical=$($h.canonical_nodes) stub=$($h.stub_nodes) found=$($h.found) L=$($h.first_len) digest=$($h.digest) completed=$($h.completed)/$($h.stubs)" }
function Run-Search([string[]]$a, [double]$killAfter = 0) {
  $log = Join-Path $Work ("run_{0}.log" -f [guid]::NewGuid().ToString('N').Substring(0, 8))
  $args2 = @('--cache-dir', $Cache, '--threads', $Threads) + $a
  $p = Start-Process -FilePath $S -ArgumentList $args2 -PassThru -NoNewWindow -RedirectStandardOutput $log -RedirectStandardError "$log.err"
  $null = $p.Handle
  if ($killAfter -gt 0) {
    if (-not $p.WaitForExit([int]($killAfter * 1000))) { Stop-Process -Id $p.Id -Force; $p.WaitForExit(); return @{ code = 'killed'; text = (Get-Content $log -Raw) } }
  } else { $p.WaitForExit() }
  @{ code = $p.ExitCode; text = ((Get-Content $log -Raw) + (Get-Content "$log.err" -Raw)) }
}
function Step([string]$name, [scriptblock]$body) {
  if ($Only.Count -and ($Only -notcontains $name)) { return }
  Write-Host "== $name"
  $t0 = Get-Date
  try { $ok = & $body } catch { Write-Host "   exception: $_"; $ok = $false }
  if ($ok) { Write-Host ("   PASS {0} ({1:N0} s)" -f $name, ((Get-Date) - $t0).TotalSeconds) } else { Write-Host "   FAIL $name"; $script:fail++ }
}
function Expect($h, $canon, $found, $L, $dig) {
  $ok = $h -and $h.canonical_nodes -eq $canon -and $h.found -eq $found -and $h.first_len -eq $L -and $h.digest -eq $dig
  if (-not $ok) { Write-Host "   expected canonical=$canon found=$found L=$L digest=$dig"; Write-Host "   got      $(if ($h) { Key $h })" }
  [bool]$ok
}
$known = @{
  14 = @('90996097', '1', '127', '0x26351547372F4DEB'); 15 = @('1134672067', '1', '151', '0x2CD45235C618FF9D');
  16 = @('13083018078', '1', '177', '0xC8E4794B2D2FB47D')
}

Step 'ranges' {
  $rf = "$Work\r14.txt"
  & $R split --order 14 --depth 3 --parts 3 --out $rf | Out-Null
  $total = 0; $files = @(); $ids = @()
  foreach ($id in 'R0001', 'R0002', 'R0003') {
    $o = "$Work\r14_$id.out"; $files += $o
    $r = Run-Search @('--order', 14, '--ranges', $rf, '--range', $id, '--out', $o, '--quiet')
    $h = Result $r.text; $total += [int]$h.stubs
  }
  $ok = ($total -eq 16361); if (-not $ok) { Write-Host "   stub total $total != 16361" }
  $m = (& $S --merge @files) | Out-String
  $ok = $ok -and $m -match 'canonical_nodes=90996097 stub_nodes=90984850 found=1 first_len=127 digest=0x26351547372F4DEB'
  Write-Host "   merged ranges: $($m.Trim())"
  # --from / --to selects exactly the middle range
  $r = Run-Search @('--order', 14, '--from', '3-1-6', '--to', '6-3-4', '--quiet'); $h = Result $r.text
  $ok = $ok -and ($h.stubs -eq '3281')
  # depth 2 and depth 3 differ in raw nodes only
  $r = Run-Search @('--order', 14, '--depth', 2, '--quiet'); $h2 = Result $r.text
  $ok = $ok -and $h2.canonical_nodes -eq '90996097' -and $h2.stub_nodes -eq '90995612' -and $h2.stubs -eq '630'
  # an unrelated selection must not resume a checkpoint
  $ck = "$Work\mismatch.ck"; Remove-Item "$ck*" -Force -ErrorAction SilentlyContinue
  $null = Run-Search @('--order', 14, '--depth', 1, '--checkpoint', $ck, '--quiet')
  $r = Run-Search @('--order', 14, '--depth', 2, '--checkpoint', $ck, '--quiet')
  $ok = $ok -and $r.code -ne 0 -and $r.text -match 'different manifest'
  $r = Run-Search @('--order', 14, '--depth', 2, '--checkpoint', $ck, '--fresh', '--quiet'); $ok = $ok -and $r.code -eq 0
  $ok
}

Add-Type -TypeDefinition @"
public static class Crc32Util {
  static uint[] t;
  static Crc32Util() { t = new uint[256]; for (uint i = 0; i < 256; i++) { uint c = i; for (int k = 0; k < 8; k++) c = (c & 1) != 0 ? (c >> 1) ^ 0xEDB88320u : c >> 1; t[i] = c; } }
  public static uint Of(byte[] d) { uint c = 0xFFFFFFFF; for (int i = 0; i < d.Length; i++) c = t[(c ^ d[i]) & 0xFF] ^ (c >> 8); return ~c; }
}
"@
# Rewrites a result file: `edit` gets the lines (without the footer) and returns the new lines; the CRC footer is recomputed.
function Rewrite-Out([string]$src, [string]$dst, [scriptblock]$edit) {
  $txt = [IO.File]::ReadAllText($src); $p = $txt.LastIndexOf('FOOTER_CRC32 ')
  $lines = @($txt.Substring(0, $p) -split "`n" | Where-Object { $_ -ne '' })
  $new = @(& $edit $lines)
  $b = (($new -join "`n") + "`n"); $crc = [Crc32Util]::Of([Text.Encoding]::ASCII.GetBytes($b))
  [IO.File]::WriteAllText($dst, $b + ('FOOTER_CRC32 0x{0:X8}' -f $crc) + "`n", [Text.Encoding]::ASCII)
}
function Merge([string[]]$files) {
  $log = Join-Path $Work ("merge_{0}.log" -f [guid]::NewGuid().ToString('N').Substring(0, 8))
  $p = Start-Process -FilePath $S -ArgumentList (@('--merge') + ($files | ForEach-Object { "`"$_`"" })) -PassThru -NoNewWindow -RedirectStandardOutput $log -RedirectStandardError "$log.err"
  $null = $p.Handle; $p.WaitForExit()
  @{ code = $p.ExitCode; text = ((Get-Content $log -Raw) + (Get-Content "$log.err" -Raw)) }
}
function Gate([bool]$cond, [string]$what) { if (-not $cond) { Write-Host "   FAIL: $what" }; $cond }

Step 'merge-guards' {
  $ok = $true
  $rf = "$Work\g14.txt"
  & $R split --order 14 --depth 3 --parts 3 --out $rf | Out-Null
  $o = @()
  foreach ($id in 'R0001', 'R0002', 'R0003') { $f = "$Work\g14_$id.out"; $null = Run-Search @('--order', 14, '--ranges', $rf, '--range', $id, '--out', $f, '--quiet'); $o += $f }
  $m = Merge $o
  $ok = (Gate ($m.code -eq 0 -and $m.text -match 'canonical_nodes=90996097 stub_nodes=90984850 found=1 first_len=127 digest=0x26351547372F4DEB profile=B16') 'disjoint ranges merge exactly') -and $ok
  $m = Merge @($o[0], $o[0]);   $ok = (Gate ($m.code -eq 3 -and $m.text -match 'overlap' -and $m.text -notmatch 'RESULT') 'the same file twice is refused') -and $ok
  $m = Merge ($o + $o[1]);      $ok = (Gate ($m.code -eq 3 -and $m.text -notmatch 'RESULT') 'a range merged twice among others is refused') -and $ok
  $null = Run-Search @('--order', 14, '--depth', 2, '--out', "$Work\g14_d2.out", '--quiet')
  $m = Merge @("$Work\g14_d2.out", $o[0]); $ok = (Gate ($m.code -eq 3 -and $m.text -match 'ancestor') 'ancestor/descendant stubs are refused') -and $ok
  # a run without ancestor information (stop_on_first stubs): CANON 0, root_counted -1, merge prints canonical n/a
  & $S --order 14 --ranges $rf --range R0001 --write-manifest "$Work\g14_m.txt" --list | Out-Null
  $mt = Get-Content "$Work\g14_m.txt" | ForEach-Object { if ($_ -match '^\d+ 14/') { ($_ -replace ' 0$', ' 1') } else { $_ } }
  Set-Content "$Work\g14_stop1.txt" $mt
  $r = Run-Search @('--order', 14, '--manifest', "$Work\g14_stop1.txt", '--out', "$Work\g14_s1.out", '--quiet')
  $h = Result $r.text
  $ok = (Gate ($r.code -eq 0 -and $h.canonical_nodes -eq 'n/a') 'stop_on_first run reports canonical n/a') -and $ok
  $s1 = Get-Content "$Work\g14_s1.out"
  $ok = (Gate (($s1 -contains 'CANON 0') -and (@($s1 | Where-Object { $_ -match '^REC ' -and $_ -notmatch ' -1$' }).Count -eq 0)) 'no-ANC file has CANON 0 and root_counted -1 on every REC') -and $ok
  $m = Merge @("$Work\g14_s1.out", $o[1], $o[2]); Write-Host "   no-ANC + 2 ranges: $($m.text.Trim())"
  $ok = (Gate ($m.code -eq 0 -and $m.text -match 'canonical_nodes=n/a' -and $m.text -match 'stub_nodes=90984850') 'no-ANC input makes canonical n/a (raw totals still exact)') -and $ok
  # a file of an older ogr_search (no CANON/ORDER/PFX lines) is treated as unknown
  Rewrite-Out $o[0] "$Work\g14_old.out" { param($l) $l | Where-Object { $_ -notmatch '^(CANON|ORDER|PFX) ' } }
  $m = Merge @("$Work\g14_old.out", $o[1], $o[2])
  $ok = (Gate ($m.code -eq 0 -and $m.text -match 'canonical_nodes=n/a' -and $m.text -match 'stub_nodes=90984850') 'old-format file: canonical n/a') -and $ok
  # profiles: B16 vs B18 protocol CRC in the header and records, unknown profile, mixed inside one file
  Rewrite-Out $o[0] "$Work\g14_b18.out" { param($l) $l | ForEach-Object { $_ -replace '0x5700AEB3', '0x5981FC5F' } }
  $m = Merge @("$Work\g14_b18.out", $o[1]);  $ok = (Gate ($m.code -eq 3 -and $m.text -match 'profile' -and $m.text -notmatch 'RESULT') 'B16 + B18 files are refused') -and $ok
  $m = Merge @("$Work\g14_b18.out");          $ok = (Gate ($m.code -eq 0 -and $m.text -match 'profile=B18') 'a B18 file alone is read as B18') -and $ok
  Rewrite-Out $o[0] "$Work\g14_x.out" { param($l) $l | ForEach-Object { $_ -replace '0x5700AEB3', '0x12345678' } }
  $m = Merge @("$Work\g14_x.out");            $ok = (Gate ($m.code -eq 3 -and $m.text -match 'unknown spec profile') 'unknown profile is refused') -and $ok
  Rewrite-Out $o[0] "$Work\g14_mix.out" { param($l) $n = 0; $l | ForEach-Object { if ($_ -match '^REC ' -and ++$n -eq 5) { $_ -replace '0x5700AEB3', '0x5981FC5F' } else { $_ } } }
  $m = Merge @("$Work\g14_mix.out");          $ok = (Gate ($m.code -eq 3 -and $m.text -match 'profile') 'one REC of another profile inside a file is refused') -and $ok
  # different orders, broken footer, missing file
  $null = Run-Search @('--order', 13, '--depth', 2, '--out', "$Work\g13.out", '--quiet')
  $m = Merge @("$Work\g13.out", $o[0]);       $ok = (Gate ($m.code -eq 3 -and $m.text -match 'different orders') 'different orders are refused') -and $ok
  $b = [IO.File]::ReadAllBytes($o[0]); $b[200] = $b[200] -bxor 1; [IO.File]::WriteAllBytes("$Work\g14_bad.out", $b)
  $m = Merge @("$Work\g14_bad.out");          $ok = (Gate ($m.code -eq 2) 'a damaged file is refused (exit 2)') -and $ok
  $m = Merge @("$Work\nonexistent.out");      $ok = (Gate ($m.code -eq 2) 'a missing file is refused (exit 2)') -and $ok
  $ok
}

Step 'bad-input' {
  $ok = $true
  # a stub rejected by validation (ancestor [3,0] is not searchable): exit 5, no --out file, canonical n/a
  Set-Content "$Work\bad_m.txt" "1 14/3-0-5 0"
  Remove-Item "$Work\bad.out" -ErrorAction SilentlyContinue
  $r = Run-Search @('--order', 14, '--manifest', "$Work\bad_m.txt", '--out', "$Work\bad.out", '--quiet'); $h = Result $r.text
  $ok = (Gate ($r.code -eq 5 -and $h.canonical_nodes -eq 'n/a' -and $r.text -match 'rejected' -and -not (Test-Path "$Work\bad.out")) 'rejected stub: exit 5, canonical n/a, no --out') -and $ok
  Set-Content "$Work\dup_m.txt" @('1 14/3-1-5 0', '1 14/3-1-6 0')
  $r = Run-Search @('--order', 14, '--manifest', "$Work\dup_m.txt", '--quiet'); $ok = (Gate ($r.code -eq 1 -and $r.text -match 'twice') 'duplicate stub id is refused') -and $ok
  Set-Content "$Work\ovl_m.txt" @('1 14/3-1-5 0', '2 14/3-1 0')
  $r = Run-Search @('--order', 14, '--manifest', "$Work\ovl_m.txt", '--quiet'); $ok = (Gate ($r.code -eq 1 -and $r.text -match 'not disjoint') 'overlapping stubs are refused') -and $ok
  $r = Run-Search @('--order', 14, '--manifest', "$Work\ovl_m.txt", '--allow-overlap', '--quiet'); $h = Result $r.text
  $ok = (Gate ($r.code -eq 0 -and $h.canonical_nodes -eq 'n/a') '--allow-overlap runs an overlapping list, canonical n/a') -and $ok
  Set-Content "$Work\mal_m.txt" @('1 14/3-1-5 0', 'garbage')
  $r = Run-Search @('--order', 14, '--manifest', "$Work\mal_m.txt", '--quiet'); $ok = (Gate ($r.code -eq 1 -and $r.text -match 'malformed manifest') 'malformed manifest line is refused, not skipped') -and $ok
  $ok
}

# every periodic checkpoint must contain the state of every running stub (no worker may be left out because it had not published yet)
Step 'ckpt-audit' {
  $ck = "$Work\audit.ck"; Remove-Item "$ck*" -Force -ErrorAction SilentlyContinue
  $a = @('--order', 16, '--depth', 1, '--checkpoint', $ck, '--checkpoint-sec', 0.3, '--stop-after-sec', 7)
  $r = Run-Search $a
  $lines = @([regex]::Matches($r.text, '\[Checkpoint\] #\d+ -> (\d+)/(\d+) stubs completed, (\d+) in flight, unsaved=(\d+)') )
  Write-Host "   $($lines.Count) periodic checkpoints"
  $ok = Gate ($lines.Count -ge 8) 'at least 8 periodic checkpoints'
  $bad = 0
  foreach ($l in $lines) { $c = [int]$l.Groups[1].Value; $t = [int]$l.Groups[2].Value; $f = [int]$l.Groups[3].Value; $u = [int]$l.Groups[4].Value; if ($u -ne 0 -or $f -lt ([math]::Min($Threads, $t - $c) - 1)) { ++$bad } }
  $ok = (Gate ($bad -eq 0) "$bad checkpoint(s) without every running stub (unsaved != 0 or too few in flight)") -and $ok
  $infl = (Select-String -Path $ck -Pattern '^INFL ' | Measure-Object).Count
  $ok = (Gate ($r.code -eq 130 -and $infl -eq $Threads) "clean stop saves all $Threads running stubs (exit $($r.code), $infl INFL records)") -and $ok
  Remove-Item "$ck*" -Force -ErrorAction SilentlyContinue
  $ok
}

$orders = if ($Full) { 14, 15, 16 } else { 14, 15 }
Step 'invariance' {
  $ok = $true
  foreach ($o in $orders) {
    $k = $known[$o]
    foreach ($d in 1, 2, 3) {
      $r = Run-Search @('--order', $o, '--depth', $d, '--quiet'); $h = Result $r.text
      $good = Expect $h $k[0] $k[1] $k[2] $k[3]
      Write-Host ("   order {0} depth {1}: {2} {3}" -f $o, $d, (Key $h), $(if ($good) { 'ok' } else { 'MISMATCH' }))
      $ok = $ok -and $good
    }
  }
  $ok
}

function Interrupt-Test([string]$kind) {
  $o = 15; $k = $known[$o]
  $ck = "$Work\int_$kind.ck"; Remove-Item "$ck*" -Force -ErrorAction SilentlyContinue
  $a = @('--order', $o, '--depth', 1, '--checkpoint', $ck, '--checkpoint-sec', 1, '--quiet')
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
    GenerateConsoleCtrlEvent(1, (uint)pi.pid);   // CTRL_BREAK_EVENT to the new group
    uint w = WaitForSingleObject(pi.hp, (uint)waitMs);
    uint code; GetExitCodeProcess(pi.hp, out code);
    if (w != 0) { TerminateProcess(pi.hp, 99); return -1; }
    return (int)code;
  }
}
"@
    $argStr = (@('--cache-dir', "`"$Cache`"", '--threads', $Threads) + ($a | ForEach-Object { if ($_ -match '\s') { "`"$_`"" } else { "$_" } })) -join ' '
    $code = [CtrlBreak]::Run($S, $argStr, $log, 5000, 30000)
    $txt = Get-Content $log -Raw
  } else {
    $p = Start-Process -FilePath $S -ArgumentList (@('--cache-dir', $Cache, '--threads', $Threads) + $a) -PassThru -NoNewWindow -RedirectStandardOutput $log -RedirectStandardError "$log.err"
    $null = $p.Handle
    Start-Sleep -Seconds 5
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
  $good = Expect $h $k[0] $k[1] $k[2] $k[3]
  Write-Host "   resumed: $(if ($r.text -match 'resumed from checkpoint[^\r\n]*') { $Matches[0] })"
  [bool]($ok -and $good -and $r.code -eq 0)
}
Step 'ctrlc' { Interrupt-Test 'ctrlc' }
Step 'stopfile' { Interrupt-Test 'stopfile' }

Step 'resume' {
  $o = 15; $k = $known[$o]
  $ck = "$Work\kill.ck"; Remove-Item "$ck*" -Force -ErrorAction SilentlyContinue
  $a = @('--order', $o, '--depth', 1, '--checkpoint', $ck, '--checkpoint-sec', 1, '--quiet')
  $rng = New-Object System.Random 7
  $kinds = 'hard', 'hard-during-write', 'hard'
  for ($i = 0; $i -lt 6; ++$i) {
    $extra = if ($kinds[$i % 3] -eq 'hard-during-write') { @('--write-delay-ms', 60) } else { @() }
    $r = Run-Search ($a + $extra) (2.5 + $rng.NextDouble() * 4)
    Write-Host "   round $($i + 1) ($($kinds[$i % 3])): $($r.code)"
    if ($r.code -eq 0) { break }
  }
  $r = Run-Search $a
  $h = Result $r.text
  Write-Host "   resumed: $(if ($r.text -match 'resumed from checkpoint[^\r\n]*') { $Matches[0] })"
  (Expect $h $k[0] $k[1] $k[2] $k[3]) -and $r.code -eq 0
}

if ($fail -eq 0) { Write-Host 'ALL PASS'; exit 0 } else { Write-Host "$fail step(s) FAILED"; exit 1 }
