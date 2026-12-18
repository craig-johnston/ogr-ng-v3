# ogr_bench GPU test suite (Windows, PowerShell). Needs a free CUDA GPU. UNTESTED when it was written: the CUDA engine of ogr_bench was only
# compiled (nvcc, sm_89 and sm_90), never run. Treat the first run as debugging; the steps are ordered from cheap to expensive.
#   build       tools\ogr_bench\build.cmd <Arch> produces an exe with the v31-gpu engine (-Build)
#   gpu-verify  --engine v31-gpu --verify-only: golden-20 + OGR-30 fixtures in one queue = 46,566,091 nodes, found 7
#   gpu-timed   --engine v31-gpu --seconds N: window N.0x s, nodes counted, no stub finished, JSON has the device facts
#   gpu-slices  quota 8192 vs 262144 (informational: 8192 was the fastest and gives ~25 ms slices in the earlier tuning)
#   gpu-ctrlc   Ctrl+Break during the window: clean exit 130 within seconds, JSON interrupted
#   all         --engine all: v31-cpu, flege-asm and v31-gpu one after the other, comparison table
# Manual follow-up (not scriptable): watch desktop responsiveness during a 60 s default run (slices ~25 ms at quota 8192).
param(
  [string]$Arch = 'sm_89',
  [string]$Cache = '',
  [switch]$Build,
  [int]$Seconds = 15,
  [int]$Gpu = 0,
  [int]$Threads = 4,
  [string[]]$Only = @(),
  [string]$Work = ''
)
$ErrorActionPreference = 'Stop'
$Only = @($Only | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$B = Join-Path $root 'tools\ogr_bench\bin\ogr_bench.exe'
if (-not $Cache) { $Cache = Join-Path $root 'build\cache' }
if (-not $Work) { $Work = Join-Path $root 'build\bench_tests' }
New-Item -ItemType Directory -Force $Work | Out-Null
$Work = (Resolve-Path $Work).Path
if ($Threads -gt 4) { $Threads = 4 }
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
  $p = Start-Process -FilePath $B -ArgumentList $a -PassThru -NoNewWindow -RedirectStandardOutput $o -RedirectStandardError $e
  $null = $p.Handle
  $p.WaitForExit()
  @{ code = $p.ExitCode; out = (Get-Content $o -Raw); err = (Get-Content $e -Raw) }
}
function Common([string[]]$a) { @('--cache-dir', $Cache, '--threads', $Threads, '--gpu', $Gpu) + $a }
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

Step 'build' {
  if (-not $Build) { Write-Host '   skipped (pass -Build to rebuild with the GPU engine)'; return $true }
  $env:CUDA_PATH = if ($env:CUDA_PATH) { $env:CUDA_PATH } else { '' }
  $o = & cmd.exe /c (Join-Path $root 'tools\ogr_bench\build.cmd') $Arch 2>&1 | Out-String
  Write-Host ($o -split "`r?`n" | Select-Object -Last 3 | Out-String)
  $o -match "BUILD_OK ogr_bench .*v31-gpu"
}
if (-not (Test-Path $B)) { throw 'tools\ogr_bench\bin\ogr_bench.exe missing: run with -Build or build it first' }
if ((& $B --engine v31-gpu --list-stubs 2>&1 | Out-String) -match 'no GPU engine') { throw 'this exe was built without the GPU engine (nvcc missing?)' }

Step 'gpu-verify' {
  $r = Run-Bench (Common @('--engine', 'v31-gpu', '--verify-only')) 'gpu_verify'
  $r.out -split "`r?`n" | Where-Object { $_ -match 'verify|GPU|golden' } | ForEach-Object { Write-Host "   $_" }
  ($r.code -eq 0) -and ($r.out -match 'verify: PASS') -and ($r.out -match '46,566,091')
}

Step 'gpu-timed' {
  $j = Join-Path $Work 'gpu_timed.json'
  $r = Run-Bench (Common @('--engine', 'v31-gpu', '--seconds', $Seconds, '--no-ratio', '--json', $j)) 'gpu_timed'
  $e = (Json $j).engines[0]
  Write-Host ("   window {0:N3} s warm-up {1:N2} s nodes {2:N0} rate {3:N3} Gn/s completed stubs {4}, gpu: {5}" -f $e.window_sec, $e.warmup_sec, $e.nodes, ($e.nodes_per_sec / 1e9), $e.stubs_completed, $e.info.gpu_name)
  ($r.code -eq 0) -and ($e.status -eq 'ok') -and ($e.window_sec -ge $Seconds) -and ($e.window_sec -lt $Seconds + 0.8) -and ($e.nodes -gt 0) -and ($e.stubs_completed -eq 0) -and ($e.verify.pass -eq $true) -and $e.info.gpu_name
}

Step 'gpu-slices' {
  $ok = $true
  foreach ($q in 8192, 262144) {
    $j = Join-Path $Work "gpu_q$q.json"
    $r = Run-Bench (Common @('--engine', 'v31-gpu', '--seconds', $Seconds, '--no-verify', '--no-ratio', '--quota', $q, '--json', $j)) "gpu_q$q"
    $e = (Json $j).engines[0]
    Write-Host ("   quota {0}: {1:N3} Gn/s" -f $q, ($e.nodes_per_sec / 1e9))
    $ok = $ok -and ($r.code -eq 0) -and ($e.status -eq 'ok')
  }
  $ok
}

Step 'gpu-ctrlc' {
  $j = Join-Path $Work 'gpu_ctrlc.json'; $log = Join-Path $Work 'gpu_ctrlc.log'
  Remove-Item $j -ErrorAction SilentlyContinue
  $a = "--cache-dir `"$Cache`" --engine v31-gpu --gpu $Gpu --seconds 60 --warmup 2 --no-verify --no-ratio --json `"$j`""
  $ms = 0
  $code = [CtrlBreak]::Run($B, $a, $log, 8000, 30000, [ref]$ms)
  $d = if (Test-Path $j) { Json $j } else { $null }
  Write-Host ("   exit code {0}, stopped {1} ms after the event, interrupted={2}" -f $code, $ms, $d.interrupted)
  ($code -eq 130) -and ($ms -lt 8000) -and ($d.interrupted -eq $true)
}

Step 'all' {
  $j = Join-Path $Work 'gpu_all.json'
  $r = Run-Bench (Common @('--engine', 'all', '--seconds', $Seconds, '--json', $j)) 'gpu_all'
  $d = Json $j
  foreach ($e in $d.engines) { Write-Host ("   {0}: {1} {2:N1} Mn/s" -f $e.engine, $e.status, ($e.nodes_per_sec / 1e6)) }
  ($r.code -eq 0) -and (@($d.engines | Where-Object { $_.status -eq 'ok' }).Count -ge 2) -and (@($d.engines | Where-Object { $_.engine -eq 'v31-gpu' -and $_.status -eq 'ok' }).Count -eq 1)
}

Write-Host ''
if ($fail) { Write-Host "TESTS BENCH GPU: $fail step(s) FAILED"; exit 1 } else { Write-Host 'TESTS BENCH GPU: ALL PASS' }
