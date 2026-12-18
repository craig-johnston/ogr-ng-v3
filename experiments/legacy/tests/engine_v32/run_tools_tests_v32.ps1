# --profile v3.2 of the tools (ogr_tables, ogr_search, ogr_verify, ogr_survey, ogr_bench, ogr_dist, ogr_ranges): CPU only, a few minutes, no timing.
# Prerequisites: the tools are built (tools\<tool>\build.cmd) and tests\engine_v32\build_cpu_v32.cmd has been run. v3.1 behaviour of every tool is checked as well.
param([string]$Cache = (Join-Path $PSScriptRoot '..\..\_internal\work\v32\cache_v31'))
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$Cache = (Resolve-Path $Cache).Path
$work = Join-Path $root 'build\tools_test_v32'
Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $work | Out-Null
$T = @{}
foreach ($n in 'tables', 'search', 'verify', 'survey', 'bench', 'dist', 'ranges') { $T[$n] = Join-Path $root "tools\ogr_$n\bin\ogr_$n.exe" }
$fail = 0
function Step([string]$name, [scriptblock]$body) {
  Write-Host "== $name"
  try { $ok = & $body } catch { Write-Host "   exception: $_"; $ok = $false }
  if ($ok) { Write-Host "   PASS $name" } else { Write-Host "   FAIL $name"; $script:fail++ }
}
function Write-Lf([string]$path, [string[]]$lines) { [IO.File]::WriteAllText($path, (($lines -join "`n") + "`n")) }   # ogr_dist reads config.txt with LF line ends
function Run([string]$exe, [string[]]$a) {
  $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'   # native stderr lines are not errors here
  try { $o = & $exe @a 2>&1 | ForEach-Object { "$_" } | Out-String; $code = $LASTEXITCODE } finally { $ErrorActionPreference = $old }
  [pscustomobject]@{ Code = $code; Text = $o }
}

Step 'ogr_tables: convert, verify, fingerprint, cross-profile refusal' {
  $d = Join-Path $work 'cache'; New-Item -ItemType Directory -Force $d | Out-Null
  Copy-Item (Join-Path $Cache 'ogr_v31_b16.tables') $d
  $c = Run $T.tables @('--profile', 'v3.2', 'convert', '--cache-dir', $d)
  $v = Run $T.tables @('--profile', 'v3.2', 'verify', '--quick', '--cache-dir', $d)
  $i = Run $T.tables @('--profile', 'v3.2', 'info', '--cache-dir', $d)
  $ok = $c.Code -eq 0 -and $v.Code -eq 0 -and $i.Text -match 'fingerprint .*: 0xD6D3B319'
  # a v3.2 file under the v3.1 name and the other way round must be refused by the other profile's loader
  $x = Join-Path $work 'cross31'; New-Item -ItemType Directory -Force $x | Out-Null
  Copy-Item (Join-Path $d 'ogr_v32_b16.tables') (Join-Path $x 'ogr_v31_b16.tables')
  $r1 = Run $T.tables @('verify', '--quick', '--cache-dir', $x)
  $y = Join-Path $work 'cross32'; New-Item -ItemType Directory -Force $y | Out-Null
  Copy-Item (Join-Path $d 'ogr_v31_b16.tables') (Join-Path $y 'ogr_v32_b16.tables')
  $r2 = Run $T.tables @('--profile', 'v3.2', 'verify', '--quick', '--cache-dir', $y)
  Write-Host "   v3.2 file as v3.1 cache: exit $($r1.Code); v3.1 file as v3.2 cache: exit $($r2.Code)"
  $ok -and $r1.Code -ne 0 -and $r2.Code -ne 0
}
$C32 = Join-Path $work 'cache'
Step 'ogr_search: order 14 depth 2, v3.1 unchanged (90,996,097) and v3.2 (91,058,653), results never merge' {
  $a = Run $T.search @('--order', '14', '--depth', '2', '--threads', '2', '--cache-dir', $Cache, '--out', (Join-Path $work 'o14_31.out'), '--quiet')
  $b = Run $T.search @('--profile', 'v3.2', '--order', '14', '--depth', '2', '--threads', '2', '--cache-dir', $C32, '--out', (Join-Path $work 'o14_32.out'), '--quiet')
  $m1 = Run $T.search @('--merge', (Join-Path $work 'o14_32.out'), (Join-Path $work 'o14_31.out'))
  $m2 = Run $T.search @('--profile', 'v3.2', '--merge', (Join-Path $work 'o14_32.out'), (Join-Path $work 'o14_31.out'))
  $m3 = Run $T.search @('--profile', 'v3.2', '--merge', (Join-Path $work 'o14_32.out'))
  ($a.Text -match 'canonical_nodes=90996097 .*found=1 first_len=127 digest=0x26351547372F4DEB') -and ($b.Text -match 'canonical_nodes=91058653 .*found=1 first_len=127 digest=0x26351547372F4DEB') -and
  $m1.Code -ne 0 -and $m2.Code -ne 0 -and $m3.Code -eq 0 -and ($m3.Text -match 'canonical_nodes=91058653')
}
Step 'ogr_verify: v3.2 spec + rules (quick), v3.1 spec (quick) unchanged' {
  $a = Run $T.verify @('--profile', 'v3.2', 'all', '--quick', '--cache-dir', $C32)
  Write-Host ($a.Text -split "`n" | Select-Object -Last 4 | Out-String).TrimEnd()
  $b = Run $T.verify @('spec', '--quick', '--cache-dir', $Cache)
  $a.Code -eq 0 -and $b.Code -eq 0
}
Step 'ogr_survey: order 14 exact, v3.1 90,996,118 and v3.2 91,058,674 (both = canonical + 21)' {
  $a = Run $T.survey @('--order', '14', '--exact', '--cache-dir', $Cache)
  $b = Run $T.survey @('--profile', 'v3.2', '--order', '14', '--exact', '--cache-dir', $C32)
  ($a.Text -match 'v31_nodes=90996118') -and ($b.Text -match 'v32_nodes=91058674')
}
Step 'ogr_bench: golden verification of both profiles (no timed window)' {
  $a = Run $T.bench @('--engine', 'v31-cpu', '--verify-only', '--no-ratio', '--threads', '4', '--cache-dir', $Cache)
  $b = Run $T.bench @('--profile', 'v3.2', '--engine', 'v32-cpu', '--verify-only', '--no-ratio', '--threads', '4', '--cache-dir', $C32)
  ($a.Text -match 'verify PASS') -and ($b.Text -match 'verify PASS')
}
Step 'ogr_ranges: profile tag' {
  $a = Run $T.ranges @('split', '--order', '14', '--depth', '3', '--parts', '2', '--out', (Join-Path $work 'r31.txt'))
  $b = Run $T.ranges @('split', '--profile', 'v3.2', '--order', '14', '--depth', '3', '--parts', '2', '--out', (Join-Path $work 'r32.txt'))
  $a.Code -eq 0 -and $b.Code -eq 0 -and -not (Select-String -Path (Join-Path $work 'r31.txt') -Pattern '^profile' -Quiet) -and (Select-String -Path (Join-Path $work 'r32.txt') -Pattern '^profile v3.2' -Quiet)
}
Step 'ogr_dist: order 12 depth 3 campaign (v3.2), with and without the host-side screen; a v3.1 dist refuses the folder' {
  $S = $T.search; $ok = $true
  foreach ($v in 'plain', 'screen') {
    $w = Join-Path $work "dist_$v"; New-Item -ItemType Directory -Force $w | Out-Null
    $cfg = @("order 12", "space_depth 3", "profile v3.2",
             "template search {bin} {profile} --manifest {manifest} --checkpoint {ckpt}.work --out {ckpt} --cleanup --threads {threads} --checkpoint-sec {ckpt_sec} --cache-dir {cache}",
             "machine box1 template=search engine=newcpu threads=2 rate_mnps=50 bin=$S cache=$C32", "range A start=- end=- machine=box1")
    Write-Lf (Join-Path $w 'config.txt') $cfg
    $null = Run $T.dist @('space', '--profile', 'v3.2', '--order', '12', '--depth', '3', '--out', (Join-Path $w 'm12.txt'))
    if ($v -eq 'screen') {
      Write-Lf (Join-Path $w 'config.txt') ($cfg + 'plan_manifest m12.txt')
      $s = Run $T.dist @('screen', '--profile', 'v3.2', '--dir', $w, '--cert-dir', (Join-Path $root 'data\v32'))
      Write-Host "   $((($s.Text -split "`n")[0]).Trim())"
      $kept = Get-ChildItem (Join-Path $w 'screen\kept_*.txt') | Select-Object -First 1
      Copy-Item $kept.FullName (Join-Path $w 'kept12.txt')
      Write-Lf (Join-Path $w 'config.txt') ($cfg + 'plan_manifest kept12.txt')
    } else { Write-Lf (Join-Path $w 'config.txt') ($cfg + 'plan_manifest m12.txt') }
    $null = Run $T.dist @('plan', '--profile', 'v3.2', '--dir', $w, '--chunks', '4')
    $null = Run $T.dist @('run', '--profile', 'v3.2', '--dir', $w, '--machine', 'box1', '--normal')
    $m = Run $T.dist @('merge', '--profile', 'v3.2', '--dir', $w)
    $line = ($m.Text -split "`n" | Where-Object { $_ -match '^totals:' }) -join ''
    Write-Host "   $v : $($line.Trim())"
    $ok = $ok -and ($m.Text -match 'VERDICT: COMPLETE') -and ($line -match 'found=1 first_len=85 xor_digest=0x9AA13BF0C35FB3CA')
    if ($v -eq 'plain') { $ok = $ok -and ($m.Text -match 'canonical nodes: 488570') } else { $ok = $ok -and ($m.Text -match 'canonical nodes: n/a') -and ($m.Text -match 'rejected by the host-side screen') }
    $r = Run $T.dist @('merge', '--dir', $w)   # a v3.1 ogr_dist must refuse the v3.2 work folder
    $ok = $ok -and ($r.Code -ne 0)
  }
  $ok
}
if ($fail -eq 0) { Write-Host 'ALL V3.2 TOOL TESTS PASSED'; exit 0 } else { Write-Host "$fail V3.2 TOOL TEST(S) FAILED"; exit 1 }
