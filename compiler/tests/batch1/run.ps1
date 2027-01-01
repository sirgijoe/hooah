# Windows run of the batch 1 checks: piped output is live, a detached program outlives its parent, more than 32 readers, long paths.
$ErrorActionPreference = "Continue"
$root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location $root
$d = "compiler\tests\batch1"
$b = Join-Path $root "build\batch1"
if (Test-Path -LiteralPath $b) { Remove-Item -LiteralPath $b -Recurse -Force }
New-Item -ItemType Directory -Force $b | Out-Null
$bad = 0
function Write-Check($name, $good, $got) { if ($good) { Write-Output "ok   $name" } else { Write-Output "FAIL ${name}: $got"; $script:bad = 1 } }
foreach ($n in @("pipe_live", "pipe_live_child", "detached")) { & .\hua.cmd build "$d\$n.hua" -OutExe "$b\$n.exe" *> "$b\$n.log" }
$out = (& "$b\pipe_live.exe" "$b\pipe_live_child.exe" | Out-String).Trim()
Write-Check "pipe_live" ($out -eq "live") $out
$out = (& "$b\detached.exe" "$b\detached.exe" "$b\det.txt" | Out-String).Trim()
$early = Test-Path -LiteralPath "$b\det.txt"
for ($i = 0; $i -lt 300 -and -not ((Test-Path -LiteralPath "$b\det.txt") -and (Get-Content -LiteralPath "$b\det.txt" -Raw)); $i++) { Start-Sleep -Milliseconds 100 }
$got = ""; if (Test-Path -LiteralPath "$b\det.txt") { $got = (Get-Content -LiteralPath "$b\det.txt" -Raw).Trim() }
Write-Check "detached" (($out -eq "started") -and (-not $early) -and ($got -eq "alive")) "$out early=$early $got"
$out = (& .\hua.cmd run "$d\many_readers.hua" 2>&1 | Select-Object -Last 1 | Out-String).Trim()
Write-Check "many_readers" ($out -eq "100 open, sum 4950") $out
$out = (& .\hua.cmd run "$d\long_path.hua" 2>&1 | Select-Object -Last 1 | Out-String).Trim()
Write-Check "long_path" ($out -eq "true long 1 true true") $out
foreach ($p in @("build\long_path_probe", "build\many_readers_probe")) { $f = Join-Path $root $p; if (Test-Path -LiteralPath $f) { cmd /c rmdir /s /q "\\?\$f" } }
exit $bad
