# Group 19 (module roots): the Windows items of run.sh. Written on Linux; first Windows run PASS Dec 20 2026 (tools\run_winsuites.ps1).
# W1 the entry given with the wrong letter case on the command line still finds the module root (names come from the real path) and passes
# W2 `use Fishing.plan` is an error on Windows too, though the file system would open fishing\plan.hua
# W3 `hua test <folder> --recursive` lists the same files, in the same order, as on Linux (proj.testlist)
# W4 (group 20) a source category folder named build (buildcat\build\, buildcat\build\perf\) is listed and tested like any other folder
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$Hua = Join-Path $Root "hua.ps1"; $HuaExe = Join-Path $Root "bin\hua.exe"; $D = Join-Path $Root "compiler\tests\modroot"
$fail = 0
function Bad($m) { Write-Host "FAIL modroot: $m"; $script:fail = 1 }
$o = @(& powershell -NoProfile -ExecutionPolicy Bypass -File $Hua test (Join-Path $D "PROJ\Fishing\plan.hua") 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0 -or -not (($o -join "`n") -match '3 examples: 3 passed, 0 failed')) { Bad "W1 wrong-case entry path: $($o -join ' | ')" }
$o = @(& powershell -NoProfile -ExecutionPolicy Bypass -File $Hua check (Join-Path $D "proj\bad_case.hua") 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -eq 0 -or -not (($o -join "`n").Contains('the folder is named `fishing`'))) { Bad "W2 case in use: $($o -join ' | ')" }
$o = @(& $HuaExe testlist (Join-Path $D "proj") --recursive 2>$null | ForEach-Object { "$_" })
$want = @(Get-Content -LiteralPath (Join-Path $D "proj.testlist") | Where-Object { $_ -ne "" })
if (($o -join "`n") -ne ($want -join "`n")) { Bad "W3 testlist: $($o -join ' | ')" }
$o = @(& $HuaExe testlist (Join-Path $D "buildcat") --recursive 2>$null | ForEach-Object { "$_" })
$want = @(Get-Content -LiteralPath (Join-Path $D "buildcat.testlist") | Where-Object { $_ -ne "" })
if (($o -join "`n") -ne ($want -join "`n")) { Bad "W4 testlist build category: $($o -join ' | ')" }
# a copy without the reject fixture bad_moved.hua: it does not compile, so the folder test fails on it (B74)
$Tmp = Join-Path ([System.IO.Path]::GetTempPath()) ("modroot." + [guid]::NewGuid().ToString("N"))
Copy-Item -Recurse (Join-Path $D "buildcat") $Tmp
Remove-Item (Join-Path $Tmp "bad_moved.hua")
$o = @(& powershell -NoProfile -ExecutionPolicy Bypass -File $Hua test $Tmp --recursive 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0 -or -not (($o -join "`n").Contains('3 files pass'))) { Bad "W4 test -r runs build\ files: $($o -join ' | ')" }
Remove-Item -Recurse -Force $Tmp
# W5 rename in a folder reached through a junction
$Tmp = Join-Path ([System.IO.Path]::GetTempPath()) ("modroot." + [guid]::NewGuid().ToString("N")); New-Item -ItemType Directory -Force "$Tmp\real\sub" | Out-Null
[IO.File]::WriteAllText("$Tmp\real\hua.toml", ""); [IO.File]::WriteAllText("$Tmp\real\pf.hua", "rule double(n Int) Int`n    n * 2`nend`n")
[IO.File]::WriteAllText("$Tmp\real\sub\app.hua", "use pf`n`nrule main(sys)`n    sys.print(pf.double(2))`nend`n")
New-Item -ItemType Junction -Path "$Tmp\link" -Target "$Tmp\real" | Out-Null
$o = @(& $HuaExe rename "$Tmp\link\pf.hua" double twice 2>&1 | ForEach-Object { "$_" })
if (-not ([IO.File]::ReadAllText("$Tmp\real\sub\app.hua").Contains("pf.twice(2)"))) { Bad "W5 rename through a junction: $($o -join ' | ')" }
[IO.Directory]::Delete("$Tmp\link"); Remove-Item -Recurse -Force $Tmp
if ($fail -eq 0) { Write-Host "modroot (Windows): all checks pass" }
exit $fail
