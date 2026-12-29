# Native plugins with threads of their own (ABI 2), Windows twin of run.sh.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$D = Join-Path $Root "compiler\tests\plugin_threads"
$T = Join-Path $Root "build\plugin_threads_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force }
New-Item -ItemType Directory -Force $T | Out-Null
$fail = 0; $n = 0
$oldRoot = $env:HUA_PLUGIN_ROOT
$env:HUA_PLUGIN_ROOT = Join-Path $D "shipped"
function Want($line, $status, $text) {
    $script:n++
    # stdout, then stderr: which of two pipes is seen first is chance
    $a = @(& cmd /c "$line 2>`"$T\err.txt`"" | ForEach-Object { "$_" }); $rc = $LASTEXITCODE
    $o = @(($a + @(Get-Content "$T\err.txt")) | ForEach-Object { "$_".TrimEnd() } | Where-Object { $_ -ne "" }) -join "|"
    if ($rc -ne $status -or $o -ne $text) { Write-Host "FAIL plugin_threads (Windows): $line`: status $rc, printed $o"; $script:fail = 1 }
}
try {
    $Live = Join-Path $T "live.exe"
    & (Join-Path $Root "hua.cmd") build (Join-Path $D "live.hua") -o $Live 2>&1 | Out-Null
    if ($LASTEXITCODE -ne 0) { Write-Host "FAIL plugin_threads (Windows): live.hua does not build"; exit 1 }
    $EnvCmd = ""
    if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
        $vw = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
        $vs = & $vw -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1
        $EnvCmd = "call `"$(Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat')`" >nul && "
    }
    $Stop = Join-Path $T "stop.exe"
    cmd /c "${EnvCmd}cl /nologo /O1 `"$D\stop.c`" /Fe:`"$Stop`" /Fo:`"$T\\`" 2>&1" | Out-Null
    $late = "hua: a thread of the native plugin did not stop within 2 seconds"
    Want "`"$Live`" post" 0 "ok 1000000 of 1000000 posts|closed 1000000"
    Want "`"$Live`" echo" 0 "ok 1000000 bytes through a queue of 5000|closed 1"
    Want "`"$Live`" once" 0 "ok one event after a wait|closed 300"
    Want "`"$Live`" end" 0 "open|closed 2|closed 1"
    Want "`"$Live`" exit" 5 "open|closed 2|closed 1"
    Want "`"$Live`" fault" 1 "open|fault[R802]: division by zero|  in main (line 157)|closed 2|closed 1"
    Want "`"$Live`" stuck" 3 "open|$late (the handle of evdemo.worker); the program ends without it"
    Want "`"$Live`" gone" 1 "ok a closed handle is out of the wait|closed 0|fault[R814]: ev.watch: no open plugin handle has an event source with this id|  in gone (line 115) <- main (line 132)"
    Want "`"$Live`" owner" 1 "fault[R821]: native rule evdemo.no_owner: made an event source or a queue, but gives no handle that could own it|  in no_owner (evdemo.hua line 37) <- main (line 135)"
    # Ctrl-Break in a program that does not ask about stop requests
    Want "`"$Stop`" `"$Live`" sleep" 0 "open|closed 2|closed 1|ended C000013A soon"
    Want "`"$Stop`" `"$Live`" next" 0 "open|closed 2|closed 1|ended C000013A soon"
    Want "`"$Stop`" `"$Live`" busy" 0 "open|$late (the handle of a native rule); the program ends without it|ended C000013A late"
    # a program with no such plugin is linked without the code that ends its threads (1.5 KB in every program, and `rec` 5% slower)
    $n++; [IO.File]::WriteAllText("$T\small.hua", "rule main(sys)`n    sys.print(`"hi`")`nend`n")
    & (Join-Path $Root "hua.cmd") build "$T\small.hua" -o "$T\small.exe" 2>&1 | Out-Null
    $has = { param($exe) [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($exe)).Contains("did not stop within 2 seconds") }
    if (-not (Test-Path -LiteralPath "$T\small.exe") -or (& $has "$T\small.exe")) { Write-Host "FAIL plugin_threads (Windows): a program with no plugin carries the code that ends plugin threads"; $fail = 1 }
    if (-not (& $has $Live)) { Write-Host "FAIL plugin_threads (Windows): live.exe lacks the text the check above looks for"; $fail = 1 }
} finally { $env:HUA_PLUGIN_ROOT = $oldRoot }
if ($fail -eq 0) { Write-Host "PASS plugin_threads (Windows) ($n checks)" }
exit $fail
