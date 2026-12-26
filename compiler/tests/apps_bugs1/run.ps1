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

# a peer that reads nothing ends n.write after 30 s, one that reads slowly does not (both run beside the rest; looked at below)
Build "net_stall"
$stall = @{}
foreach ($k in @("stall", "slow")) { $stall[$k] = Start-Process -FilePath "$T\net_stall.exe" -ArgumentList "`"$T\net_stall.exe`" $k" -RedirectStandardOutput "$T\$k.out" -NoNewWindow -PassThru }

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

# a port that is listened on is taken, also under another address
Build "port_taken"
RunIn $T "`"$T\port_taken.exe`""
Test-Line "taken reopened" "net.listen on a taken port"

# write_some, connect_start/connect_poll and with_timeout: none of them waits longer than asked
Build "nowait_server"
Build "net_nowait"
RunIn $T "`"$T\net_nowait.exe`" `"$T\nowait_server.exe`""
Test-Line "stopped true, fast true, read all true, then 5" "write_some to a peer that does not read"
Test-Line "quick true, ready 1, open true, read 2" "connect_start, wait, connect_poll"
Test-Line "open false, fast true" "connect_start to an address that does not answer"
Test-Line "refused: Fail" "connect_start to a refused port"
Test-Line "timed out, in time true" "with_timeout on a reply that trickles in"
Test-Line "stream failed:timed out, in time true" "with_timeout on a stream"
Test-Line "fake true" "with_timeout on a fake client"

# a web server goes on serving while one client does not read its answer
$script:n++
$script:lines = @(& cmd /c "`"$Hua`" build `"$Root\plugins\httpd\tests\slow_reader.hua`" -OutExe `"$T\slow_reader.exe`" 2>&1" | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0) { Write-Output "FAIL apps_bugs1 (Windows): build slow_reader.hua: $($script:lines -join ' | ')"; $script:fail = 1 }
RunIn $T "`"$T\slow_reader.exe`""
Test-Line "asked 1, quick true, other true, whole true" "httpd and a client that does not read"

# files.sync
Build "sync_real"
New-Item -ItemType Directory -Force "$T\sy" | Out-Null
RunIn "$T\sy" "`"$T\sync_real.exe`" check"
Test-Line "file: Pass(Nothing) one" "files.sync"
Test-Line "replace: Pass(Nothing) Pass(Nothing)" "files.sync"
Test-Line "empty, not ASCII: Pass(Nothing)" "files.sync"
Test-Line "missing: Fail(fs.NotFound(path: `"none`")) Fail(fs.NotFound(path: `"none/a.txt`"))" "files.sync"
Test-Line "slash: Fail(fs.NotFound(path: `"d/in/a.txt/`"))" "files.sync"
Test-Line "folder: Fail(fs.Failed(path: `"d`", reason: `"sync takes a file, not a folder`"))" "files.sync"
Test-Line "absolute: true" "files.sync"

foreach ($k in @("stall", "slow")) { if (-not $stall[$k].WaitForExit(120000)) { $stall[$k].Kill() }; $stall[$k].WaitForExit() }
$script:lines = @(Get-Content -LiteralPath "$T\stall.out")
Test-Line "stall: TimedOut, after 30 s true" "n.write to a peer that reads nothing"
Test-Line "still open: 100" "n.write to a peer that reads nothing"
$script:lines = @(Get-Content -LiteralPath "$T\slow.out")
Test-Line "slow: Pass, one write over 30 s true" "n.write to a peer that reads slowly"

& cmd /c "rmdir /s /q `"$T`""
if ($fail -eq 0) { Write-Output "apps_bugs1 (Windows): $n checks, 0 failed" }
exit $fail
