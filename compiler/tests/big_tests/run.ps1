# Windows twin of run.sh: a file with many examples compiles fast with cl /O2 (500 examples took over a minute, 540 real ones 12 minutes).
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$D = "compiler\tests\big_tests"; $T = Join-Path $Root "build\big_tests_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force }
New-Item -ItemType Directory -Force $T | Out-Null
$script:fail = 0; $n = 0
function Write-Bad($m) { Write-Host "FAIL big_tests: $m"; $script:fail = 1 }
# the largest number of setjmp calls in one C function (a function ends at a `}` in column 1), then the number of them all
function Get-Most($files) {
    $m = 0; $all = 0
    foreach ($f in $files) { $c = 0; foreach ($l in [IO.File]::ReadLines($f)) { if ($l.Contains("setjmp(")) { $c++; $all++ } elseif ($l.StartsWith("}")) { if ($c -gt $m) { $m = $c }; $c = 0 } } }
    "$m $all"
}
$saved = @{}
foreach ($k in "HUA_VERIFY", "HUA_TYPED", "HUA_SPLIT") { $saved[$k] = [Environment]::GetEnvironmentVariable($k); [Environment]::SetEnvironmentVariable($k, $null) }

$src = (0..499 | ForEach-Object { ">> add($_, 1) == $($_ + 1)" }) -join "`n"
[IO.File]::WriteAllText("$T\many.hua", $src + "`nrule add(a Int, b Int) Int`n    a + b`nend`n")
$n++; & "$Root\bin\hua.exe" test "$T\many.hua" "$T\many.c" *> $null
$r = Get-Most @("$T\many.c"); if ($r -ne "1 500") { Write-Bad "setjmp calls in one C function, and in all: $r, want 1 500" }
$n++; & "$Root\bin\hua.exe" test "$T\many.hua" "$T\split.c" --split *> $null
$r = Get-Most @(Get-ChildItem "$T\split.c*" -Filter *.c | ForEach-Object { $_.FullName }); if ($r -ne "1 500") { Write-Bad "one C file per module: setjmp calls in one C function, and in all: $r, want 1 500" }

$n++; $pre = ""
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vc = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1
    $pre = "call `"$vc\VC\Auxiliary\Build\vcvars64.bat`" >nul && "
}
[IO.File]::WriteAllText("$T\cl.cmd", "@${pre}cl /nologo /c /O2 /std:c11 /I compiler\runtime `"$T\many.c`" /Fo`"$T\many.obj`" >`"$T\cl.log`" 2>&1`r`n")
$p = Start-Process -FilePath "$T\cl.cmd" -WorkingDirectory $Root -WindowStyle Hidden -PassThru; $null = $p.Handle
if (-not $p.WaitForExit(180000)) { & taskkill /T /F /PID $p.Id *> $null; Write-Bad "500 examples do not compile with cl /O2 in 180 s" }
elseif ($p.ExitCode -ne 0 -or -not (Test-Path -LiteralPath "$T\many.obj")) { Write-Bad "cl /O2 (exit $($p.ExitCode)): $(Get-Content -LiteralPath "$T\cl.log" -TotalCount 3)" }

# failures and faults are reported as before, in order, one C file or one per module
foreach ($s in "1", "0") {
    $n++; $env:HUA_SPLIT = $s
    $o = @(& cmd /c "`"$Root\hua.cmd`" test $D\few.hua 2>&1" | ForEach-Object { "$_" }); $rc = $LASTEXITCODE; $all = $o -join "|"
    if ($rc -ne 1 -or $all -notmatch "6 examples: 4 passed, 2 failed") { Write-Bad "few.hua, HUA_SPLIT=$s (exit $rc): $all" }
    $lines = @($o | Where-Object { $_ -match "^FAIL .*?line (\d+)" } | ForEach-Object { [regex]::Match($_, "line (\d+)").Groups[1].Value }) -join " "
    if ($lines -ne "9 10") { Write-Bad "few.hua, HUA_SPLIT=${s}: want FAIL at line 9, then 10, got: $lines" }
}
foreach ($k in $saved.Keys) { [Environment]::SetEnvironmentVariable($k, $saved[$k]) }
if ($script:fail -eq 0) { Write-Host "big_tests (Windows): ok ($n checks)" }
exit $script:fail
