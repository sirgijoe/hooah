# One event loop (Dec 2026), Windows twin of run.sh. Usage: run.ps1 [seconds of idling, default 3]
param([int]$Secs = 3)
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$Hua = Join-Path $Root "hua.cmd"
$D = Join-Path $Root "compiler\tests\events"
$T = Join-Path $Root "build\events_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force }
New-Item -ItemType Directory -Force $T | Out-Null
$fail = 0; $n = 0
function Ok($good, $what) { $script:n++; if (-not $good) { Write-Host "FAIL events (Windows): ${what}: $((($script:out) | Where-Object { $_ -notmatch '^ok ' } | Select-Object -First 6) -join ' | ')"; $script:fail = 1 } }
function Run($exe, [string]$line) { $script:out = @(& cmd /c "`"$exe`" $line 2>&1" | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE }
function Oks($count, $what) { Ok ($rc -eq 0 -and @($out | Where-Object { $_ -match '^ok ' }).Count -eq $count -and -not ($out -match '^FAIL')) $what }

Run $Hua "run `"$D\clock_us.hua`""; Ok ($out -contains "clock_us ok") "clock_us"
Run $Hua "run `"$D\sleep_time.hua`""; Ok ($out -contains "sleep_time ok") "sleep_time: $out"
$Live = Join-Path $T "live.exe"
Run $Hua "build `"$D\live.hua`" -o `"$Live`""; Ok ($rc -eq 0) "live.hua builds"
Run $Live "mixed live.exe"; Oks 23 "a socket, a child and a timer in one wait"
Run $Live "many live.exe"; Oks 1 "40 connections and 12 children"

$g = Start-Process -FilePath $Live -ArgumentList "gone", "x" -PassThru -NoNewWindow -RedirectStandardOutput "$T\gone.out"; $null = $g.Handle; $kb = 0
while (-not $g.HasExited) { $g.Refresh(); try { $kb = [Math]::Max($kb, $g.PeakWorkingSet64 / 1024) } catch { }; Start-Sleep -Milliseconds 5 }
$out = @(Get-Content "$T\gone.out"); $rc = $g.ExitCode; Oks 1 "a million timers that fire once"; Ok ($kb -gt 0 -and $kb -lt 20000) "a million timers that fire once take $kb KB"

# idle: no processor time at all
$p = Start-Process -FilePath $Live -ArgumentList "idle", "live.exe", ($Secs * 1000 + 3000) -PassThru -NoNewWindow -RedirectStandardOutput "$T\idle.out" -RedirectStandardError "$T\idle.err"
$null = $p.Handle
for ($i = 0; $i -lt 300 -and -not ((Get-Content "$T\idle.err" -ErrorAction SilentlyContinue) -contains "idle from here"); $i++) { Start-Sleep -Milliseconds 100 }
Start-Sleep -Milliseconds 300
$p.Refresh(); $a = $p.TotalProcessorTime.TotalMilliseconds
Start-Sleep -Seconds $Secs
$p.Refresh(); $b = $p.TotalProcessorTime.TotalMilliseconds
[void]$p.WaitForExit(60000)
$out = @(Get-Content "$T\idle.out"); $rc = $p.ExitCode
Oks 4 "idle"
Ok ($b - $a -lt 1) "idle for $Secs s took $($b - $a) ms of processor time"

$Break = Join-Path $Root "build\signal_win\send_break.exe"   # made by the signal_win suite, which runs earlier
if (Test-Path -LiteralPath $Break) { Run $Break "`"$Live`" clean `"$T\ready.txt`""; Ok ($out -contains "OK clean" -and ($out -match '^ok a stop request wakes the wait \(CTRL_BREAK\)')) "Ctrl-Break wakes the wait" }
else { Write-Host "SKIP events: Ctrl-Break (run the signal_win suite first)" }

Run $Hua "build `"$D\faults.hua`" -o `"$T\faults.exe`""
$i = 0
foreach ($want in "would wait for ever", "would wait for ever", "cannot watch a fake network", "cannot watch a real network", "1 millisecond to 366 days", "needs a fake clock", "fake_source is a test call", "fake_post is a test call", "fake_post_in is a test call", "at least 1 thing", "no fake_source of this loop gave this id", "must be 0 ms or more", "only the ids that its own fake_source gave", "0 milliseconds to 366 days", "no timer of this loop has this id", "no timer of this loop has this id", "would wait for ever") {
    Run "$T\faults.exe" "$i"; Ok (($out -join "`n").Contains("fault[R814]") -and ($out -join "`n").Contains($want)) "faults $i"; $i++
}
# with a real window
$EnvCmd = ""
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $vw = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vw -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1
    $EnvCmd = "call `"$(Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat')`" >nul && "
}
$out = @(cmd /c "${EnvCmd}cl /nologo /O1 `"$D\send.c`" /Fe:`"$T\send.exe`" /Fo:`"$T\\`" user32.lib 2>&1"); $rc = $LASTEXITCODE; Ok ($rc -eq 0) "send.c builds"
$LiveUi = Join-Path $T "live_ui.exe"
Run $Hua "build `"$D\live_ui.hua`" -o `"$LiveUi`""; Ok ($rc -eq 0) "live_ui.hua builds"
Run $LiveUi "mixed live_ui.exe send.exe"; Oks 7 "a key, a socket, a child and a timer in one wait"
Run $LiveUi "step x x"; Oks 5 "u.step"
# A key or click ends the window's move loop (done:3): that try proves nothing, so drag again. A late beat is never tried again.
foreach ($try in 1..3) {
    Run $LiveUi "drag live_ui.exe send.exe $($Secs * 1000)"
    if (-not ($out -match 'in the drag all the time \(done:3\)')) { break }
    if ($try -lt 3) { Write-Host "     a drag does not stop the program: try $try was interrupted, dragging again" }
}
Oks 2 "a drag does not stop the program"
Write-Host ("     " + ($out -join "; "))
Run $LiveUi "flood live_ui.exe send.exe"; Oks 2 "the window thread under load"
Write-Host ("     " + ($out -join "; "))
# Someone's key or pointer over the window wakes the wait and costs a processor tick: a disturbed try is measured again.
# A wait that really is busy fails every try.
foreach ($try in 1..3) {
    $p = Start-Process -FilePath $LiveUi -ArgumentList "idle", "x", "x", ($Secs * 1000 + 3000) -PassThru -NoNewWindow -RedirectStandardOutput "$T\idle.out" -RedirectStandardError "$T\idle.err"
    $null = $p.Handle
    for ($i = 0; $i -lt 300 -and -not ((Get-Content "$T\idle.err" -ErrorAction SilentlyContinue) -contains "idle from here"); $i++) { Start-Sleep -Milliseconds 100 }
    Start-Sleep -Milliseconds 300
    $p.Refresh(); $a = $p.TotalProcessorTime.TotalMilliseconds
    Start-Sleep -Seconds $Secs
    $p.Refresh(); $b = $p.TotalProcessorTime.TotalMilliseconds
    [void]$p.WaitForExit(60000)
    $out = @(Get-Content "$T\idle.out"); $rc = $p.ExitCode
    $clean = $rc -eq 0 -and @($out | Where-Object { $_ -match '^ok ' }).Count -eq 1 -and $b - $a -lt 1
    if ($clean) { break }
    if ($try -lt 3) { Write-Host "     idle with a window: try $try disturbed ($($b - $a) ms; $($out -join '; ')), measuring again" }
}
Oks 1 "idle with a window"
Ok ($b - $a -lt 1) "idle with a window for $Secs s took $($b - $a) ms of processor time"

if ($fail -eq 0) { Write-Host "PASS events ($n checks)" }
exit $fail
