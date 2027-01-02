# Windows twin of run.sh: a fault leaves a report in the file the user set (HUA_FAULT_FILE) or the program chose (files.fault_report),
# and in no file the program's capability does not reach.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$Hua = Join-Path $Root "hua.cmd"
$D = Join-Path $Root "compiler\tests\fault_report"
$T = Join-Path $Root "build\fault_report_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force }
New-Item -ItemType Directory -Force "$T" | Out-Null
$env:HUA_FAULT_FILE = $null
$fail = 0; $n = 0
function Ok($good, $what) { $script:n++; if (-not $good) { Write-Host "FAIL fault_report (Windows): ${what}: exit $($script:rc): $((($script:out) | Select-Object -First 6) -join ' | ')"; $script:fail = 1 } }
function Run($exe, $a) { $script:out = @(& $exe @a 2>&1 | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE; $script:all = $script:out -join "`n" }
function Text($f) { if (Test-Path -LiteralPath $f) { [string][System.IO.File]::ReadAllText($f) } else { "" } }
function Report($f, $code, $what) {
    $s = Text $f
    Ok ($s.Contains("fault[$code]: ") -and $s.Contains("  in ") -and $s -match 'time: 20\d\d-\d\d-\d\dT\d\d:\d\d:\d\dZ') $what
}
foreach ($f in @("env", "prog", "deep", "tail", "refused", "quiet")) { Run $Hua @("build", "$D\$f.hua", "-o", "$T\$f.exe"); Ok ($rc -eq 0) "build $f" }

Run "$T\env.exe" @(); Ok ($rc -eq 1 -and $all.Contains("fault[R803]")) "no setting"
$env:HUA_FAULT_FILE = "$T\user $([char]0x00E9).txt"   # a name outside ASCII
Run "$T\env.exe" @(); Ok ($rc -eq 1 -and $all.Contains("fault[R803]")) "stderr keeps the fault"
Report $env:HUA_FAULT_FILE "R803" "the user's file"
Run "$T\env.exe" @()
Ok (([regex]::Matches((Text $env:HUA_FAULT_FILE), "hooah fault report")).Count -eq 2) "two reports"
$env:HUA_FAULT_FILE = "$T\no\such\folder.txt"
Run "$T\env.exe" @(); Ok ($rc -eq 1 -and $all.Contains("fault[R803]")) "unwritable setting"
$env:HUA_FAULT_FILE = $null

New-Item -ItemType Directory -Force "$T\d" | Out-Null
Run "$T\prog.exe" @("$T\d"); Ok ($rc -eq 1) "program's file"; Report "$T\d\crash.txt" "R803" "the program's file"
foreach ($f in @("deep", "tail")) { Run "$T\$f.exe" @("$T\$f.txt"); Ok ($rc -eq 1) $f; Report "$T\$f.txt" "R815" "$f report" }

New-Item -ItemType Directory -Force "$T\r", "$T\elsewhere" | Out-Null
New-Item -ItemType Junction -Path "$T\r\link.txt" -Target "$T\elsewhere" | Out-Null
Run "$T\refused.exe" @("$T\r"); Ok ($rc -eq 1 -and @($out | Where-Object { $_ -ceq "refused" }).Count -eq 2) "refused outside the folder and through a junction"
Ok (-not (Test-Path -LiteralPath "$T\outside.txt")) "nothing outside the folder"

Run "$T\quiet.exe" @("$T\quiet.txt"); Ok ($rc -eq 0 -and (Test-Path -LiteralPath "$T\quiet.txt") -and (Text "$T\quiet.txt") -eq "") "no fault, empty file"
$env:HUA_FAULT_FILE = "$T\test.txt"
Run $Hua @("test", "$D\quiet.hua"); Ok ($all.Contains("2 examples: 1 passed, 1 failed") -and -not (Test-Path -LiteralPath "$T\test.txt")) "a fault under hua test writes no report"
$env:HUA_FAULT_FILE = $null
cmd /c "rmdir `"$T\r\link.txt`""

if ($fail -eq 0) { Write-Host "PASS fault_report ($n checks)" }
exit $fail
