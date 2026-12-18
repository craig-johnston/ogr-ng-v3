# ogr_search GPU test suite. UNTESTED: written while the GPU was busy; run it when the GPU is free (first run: expect to debug).
#   -Arch sm_89|sm_90   -Cache <table cache dir>   -Choose16 <file> (only to build a missing cache)   -SkipBuild   -Gpu <index>
# Steps: build (CPU + CUDA), then the engine=gpu runs below; every canonical_nodes / found / first_len / digest must equal the
# known totals (the same values the CPU engine gives, tests\search\run_search_tests.ps1) and the checkpoint/resume paths must be exact.
param(
  [string]$Arch = 'sm_89',
  [string]$Cache = '',
  [string]$Choose16 = '',
  [int]$Gpu = 0,
  [switch]$SkipBuild,
  [string]$Work = ''
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
if (-not $SkipBuild) { & cmd /c "`"$root\tools\ogr_search\build.cmd`" gpu $Arch"; if ($LASTEXITCODE -ne 0) { throw 'gpu build failed' } }
$S = Join-Path $root 'tools\ogr_search\bin\ogr_search.exe'
$R = Join-Path $root 'tools\ogr_ranges\bin\ogr_ranges.exe'
if (-not $Cache) { $Cache = Join-Path $root 'build\cache' }
if ($Choose16 -and -not (Test-Path (Join-Path $Cache 'ogr_v31_b16.tables'))) { New-Item -Force -ItemType Directory $Cache | Out-Null; Copy-Item $Choose16 (Join-Path $Cache 'choose16.bin') -Force }
if (-not $Work) { $Work = Join-Path $root 'build\search_tests_gpu' }
New-Item -ItemType Directory -Force $Work | Out-Null
$Work = (Resolve-Path $Work).Path
$fail = 0
function Result([string]$text) {
  $m = [regex]::Matches($text, 'RESULT engine=[^\r\n]*'); if ($m.Count -eq 0) { return $null }
  $h = @{}; foreach ($kv in [regex]::Matches($m[$m.Count - 1].Value, '(\w+)=(\S+)')) { $h[$kv.Groups[1].Value] = $kv.Groups[2].Value }; $h
}
function Gpu-Run([string[]]$a, [double]$killAfter = 0) {
  $log = Join-Path $Work ("g_{0}.log" -f [guid]::NewGuid().ToString('N').Substring(0, 8))
  $p = Start-Process -FilePath $S -ArgumentList (@('--engine', 'gpu', '--gpu', $Gpu, '--cache-dir', $Cache) + $a) -PassThru -NoNewWindow -RedirectStandardOutput $log -RedirectStandardError "$log.err"
  $null = $p.Handle
  if ($killAfter -gt 0) { if (-not $p.WaitForExit([int]($killAfter * 1000))) { Stop-Process -Id $p.Id -Force; $p.WaitForExit(); return @{ code = 'killed'; text = (Get-Content $log -Raw) } } } else { $p.WaitForExit() }
  @{ code = $p.ExitCode; text = ((Get-Content $log -Raw) + (Get-Content "$log.err" -Raw)) }
}
function Step([string]$name, [scriptblock]$body) {
  Write-Host "== $name"; $t0 = Get-Date
  try { $ok = & $body } catch { Write-Host "   exception: $_"; $ok = $false }
  if ($ok) { Write-Host ("   PASS {0} ({1:N0} s)" -f $name, ((Get-Date) - $t0).TotalSeconds) } else { Write-Host "   FAIL $name"; $script:fail++ }
}
function Expect($h, $canon, $found, $L, $dig) {
  $ok = $h -and $h.canonical_nodes -eq $canon -and $h.found -eq $found -and $h.first_len -eq $L -and $h.digest -eq $dig
  if (-not $ok) { Write-Host "   expected canonical=$canon found=$found L=$L digest=$dig"; Write-Host "   got      $($h | Out-String)" }
  [bool]$ok
}

Step 'order 14 depth 2 (canonical 90,996,097; raw 90,995,612)' {
  $r = Gpu-Run @('--order', 14, '--depth', 2); $h = Result $r.text; Write-Host $r.text
  (Expect $h '90996097' '1' '127' '0x26351547372F4DEB') -and $h.stub_nodes -eq '90995612'
}
Step 'order 14 depth 3 (cut invariance on the GPU)' {
  $r = Gpu-Run @('--order', 14, '--depth', 3); Expect (Result $r.text) '90996097' '1' '127' '0x26351547372F4DEB'
}
Step 'order 16 depth 3' {
  $r = Gpu-Run @('--order', 16, '--depth', 3); Expect (Result $r.text) '13083018078' '1' '177' '0xC8E4794B2D2FB47D'
}
Step 'ranges + merge (order 14, 3 parts)' {
  $rf = "$Work\r14.txt"; & $R split --order 14 --depth 3 --parts 3 --out $rf | Out-Null
  $files = @()
  foreach ($id in 'R0001', 'R0002', 'R0003') { $o = "$Work\g14_$id.out"; $files += $o; $null = Gpu-Run @('--order', 14, '--ranges', $rf, '--range', $id, '--out', $o, '--quiet') }
  $m = (& $S --merge @files) | Out-String; Write-Host "   $($m.Trim())"
  $m -match 'canonical_nodes=90996097 stub_nodes=90984850 found=1 first_len=127 digest=0x26351547372F4DEB'
}
Step 'checkpoint resume after a hard kill (order 16 depth 3)' {
  $ck = "$Work\gk.ck"; Remove-Item "$ck*" -Force -ErrorAction SilentlyContinue
  $a = @('--order', 16, '--depth', 3, '--checkpoint', $ck, '--checkpoint-sec', 2)
  $r = Gpu-Run $a 6; Write-Host "   first run: $($r.code)"
  $r = Gpu-Run $a; Write-Host "   $(if ($r.text -match 'resumed from checkpoint[^\r\n]*') { $Matches[0] })"
  (Expect (Result $r.text) '13083018078' '1' '177' '0xC8E4794B2D2FB47D') -and $r.code -eq 0
}
Step 'STOP file -> exit 130 -> resume (order 16 depth 3)' {
  $ck = "$Work\gs.ck"; Remove-Item "$ck*" -Force -ErrorAction SilentlyContinue
  $a = @('--order', 16, '--depth', 3, '--checkpoint', $ck, '--checkpoint-sec', 60)
  $log = "$Work\gs.log"
  $p = Start-Process -FilePath $S -ArgumentList (@('--engine', 'gpu', '--gpu', $Gpu, '--cache-dir', $Cache) + $a) -PassThru -NoNewWindow -RedirectStandardOutput $log -RedirectStandardError "$log.err"
  $null = $p.Handle; Start-Sleep -Seconds 8; New-Item -ItemType File "$ck.stop" | Out-Null; $null = $p.WaitForExit(60000)
  Write-Host "   exit code $($p.ExitCode) (expect 130)"
  $ok = $p.ExitCode -eq 130
  $r = Gpu-Run $a; $ok -and (Expect (Result $r.text) '13083018078' '1' '177' '0xC8E4794B2D2FB47D')
}
Step 'hybrid: GPU + 2 CPU workers on one queue (order 15 depth 2)' {
  $r = Gpu-Run @('--order', 15, '--depth', 2, '--cpu-workers', 2); Expect (Result $r.text) '1134672067' '1' '151' '0x2CD45235C618FF9D'
}
if ($fail -eq 0) { Write-Host 'ALL PASS'; exit 0 } else { Write-Host "$fail step(s) FAILED"; exit 1 }
