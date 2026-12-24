# Windows twin of run.sh: fixes for bugs the app builders found (Dec 2026, second batch).
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$Hua = Join-Path $Root "hua.cmd"
$D = Join-Path $Root "compiler\tests\apps_bugs1"
$T = Join-Path $Root "build\apps_bugs1_win"
if (Test-Path -LiteralPath $T) { & cmd /c "rmdir /s /q `"$T`"" }
New-Item -ItemType Directory -Force $T | Out-Null
$fail = 0; $n = 0; $lines = @()
function Test-Line($want, $what) { $script:n++; if ($script:lines -cnotcontains $want) { Write-Output "FAIL apps_bugs1 (Windows): ${what}: lacks [$want]: $(($script:lines | Select-Object -First 12) -join ' | ')"; $script:fail = 1 } }
function Build($name) { $script:lines = @(& cmd /c "`"$Hua`" build `"$D\$name.hua`" -OutExe `"$T\$name.exe`" 2>&1" | ForEach-Object { "$_" }); $script:n++; if ($LASTEXITCODE -ne 0) { Write-Output "FAIL apps_bugs1 (Windows): build $name.hua: $($script:lines -join ' | ')"; $script:fail = 1 } }
function RunIn($dir, $line) { Push-Location -LiteralPath $dir; $script:lines = @(& cmd /c "$line 2>&1" | ForEach-Object { "$_" }); Pop-Location }

# a write does not go through a link that leads nowhere. A junction always works; a file symlink only where the account may make one
Build "link_write"
foreach ($kind in @("junction", "symlink")) {
    $w = "$T\lw_$kind"
    New-Item -ItemType Directory -Force "$w\in", "$w\out" | Out-Null
    if ($kind -eq "junction") { & cmd /c "mklink /j `"$w\in\dangle`" `"$w\out\new`" >nul 2>nul" } else { & cmd /c "mklink `"$w\in\dangle`" `"$w\out\new`" >nul 2>nul" }
    if ($LASTEXITCODE -ne 0) { if ($kind -eq "junction") { Write-Output "FAIL apps_bugs1 (Windows): no junction"; $fail = 1 } else { Write-Output "note: no right to make a symbolic link here; that part was not run" }; continue }
    RunIn $w "`"$T\link_write.exe`""
    foreach ($c in @("write", "write_bytes", "append")) { Test-Line "${c}: Fail(fs.Failed(path: `"in/dangle`", reason: `"it is a link to a file that does not exist`"))" "$c to a dangling $kind" }
    Test-Line "made outside: false" "write to a dangling $kind"
    Test-Line "new: Pass(Nothing) Pass(Nothing) ab" "a new file"
    Test-Line "new append: Pass(Nothing) Pass(Nothing) 12" "append to a new file"
    if (@(Get-ChildItem -LiteralPath "$w\out" -Force).Count -ne 0) { Write-Output "FAIL apps_bugs1 (Windows): a file was made outside through the $kind"; $fail = 1 }
}

# a child's zero bytes and lines over 8 MB, and programs that ended do not count toward the 16
Build "child_out"
RunIn $T ".\child_out.exe .\child_out.exe nul"
Test-Line "poll: 11 true" "zero bytes from a child"
Test-Line "read_line: 4 true" "zero bytes from a child"
Test-Line "fake: true true" "zero bytes from a fake child"
RunIn $T ".\child_out.exe .\child_out.exe long"
Test-Line "poll: 4500006 characters, whole true, done:0" "a line of 9 MB"
Test-Line "read_line: 4500004 characters, whole true, last end" "a line of 9 MB"
Test-Line "many lines: 300000, quick true" "20 MB of lines"
RunIn $T ".\child_out.exe .\child_out.exe slots"
Test-Line "ended: 0 refused, 40 still say done" "40 programs that ended"
Test-Line "running: 0 failed:16 programs are already running" "the 17th running program"
Test-Line "after one is closed: true" "the 17th running program"
Test-Line "missing: 0 failed:could not start the program" "a program that is not there"

# a zero byte does not cut sys.read_line
Build "stdin_line"
[IO.File]::WriteAllBytes("$T\in.bin", [byte[]](97, 0, 98, 10, 99, 10, 0))
RunIn $T "`"$T\stdin_line.exe`" < in.bin"
Test-Line "1: 3 true" "zero byte on standard input"
Test-Line "2: 1 true" "zero byte on standard input"
Test-Line "3: 1 true" "zero byte on standard input"

& cmd /c "rmdir /s /q `"$T`""
if ($fail -eq 0) { Write-Output "apps_bugs1 (Windows): $n checks, 0 failed" }
exit $fail
