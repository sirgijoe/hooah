# Windows twin of run.sh: child programs (S2, S7, S8, S9 of the Dec 2026 cold review).
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$Hua = Join-Path $Root "hua.cmd"
$D = Join-Path $Root "compiler\tests\child_procs"
$T = Join-Path $Root "build\child_procs_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force -ErrorAction SilentlyContinue }
New-Item -ItemType Directory -Force $T, "$T\app\bin", "$T\work\sub\bin", "$T\work\bin", "$T\on path" | Out-Null
$fail = 0; $n = 0; $lines = @()
function Bad($m) { Write-Output "FAIL child_procs (Windows): $m"; $script:fail = 1 }
function Test-Line($want, $what) { $script:n++; if ($script:lines -cnotcontains $want) { Bad "${what}: lacks [$want]: $(($script:lines | Select-Object -First 14) -join ' | ')" } }
[Console]::OutputEncoding = New-Object System.Text.UTF8Encoding $false
$X = "$T\app\child_procs.exe"
$lines = @(& cmd /c "`"$Hua`" build `"$D\child_procs.hua`" -OutExe `"$X`" 2>&1" | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0) { Bad "build child_procs.hua: $($lines -join ' | ')"; exit 1 }

# S2: by its path, with a sign in its own name, by its name on PATH, and with the dot at the end that Windows ignores
$pass = "@echo off`r`n`"$X`" args %*`r`n"
foreach ($s in "$T\pass.cmd", "$T\on path\100% & on.bat", "$T\on path\on_path.cmd") { [System.IO.File]::WriteAllText($s, $pass) }
$env:PATH = "$T\on path;$env:PATH"
Push-Location "$T\work"
foreach ($s in "$T\pass.cmd", "$T\on path\100% & on.bat", "on_path.cmd", "$T\pass.cmd.", "..\pass.CMD") {
    $lines = @(& $X scripts $X $s | ForEach-Object { "$_" })
    $n++; if (@($lines -cmatch 'CHANGED:').Count -gt 0) { Bad "S2 ${s}: $(@($lines -cmatch 'CHANGED:') -join ' | ')" }
    Test-Line 'sent 16 lists' "S2 $s"
    foreach ($q in "quote", "quotes") { Test-Line "${q}: proc: failed to start program: ``S`` is a .cmd or .bat file: an argument with a ```"`` in it cannot reach one unchanged" "S2 $s" }
    foreach ($q in "line break", "return") { Test-Line "${q}: proc: failed to start program: ``S`` is a .cmd or .bat file: an argument with a line break or another control character in it cannot reach one unchanged" "S2 $s" }
    Test-Line 'last sign: proc: failed to start program: `S` is a .cmd or .bat file: an argument that ends in `\` and has a space or a sign like `&` in it cannot reach one unchanged' "S2 $s"
    Test-Line '7000 long: same' "S2 $s"
    Test-Line '9000 long: proc: failed to start program: `S` is a .cmd or .bat file: its arguments are too long for one (8191 characters in all, a `%` counts as 8)' "S2 $s"
    Test-Line 'start: ["%USERNAME%","a&echo INJECTED"]' "S2 start $s"
    Test-Line 'start with a quote: 0 failed:it is a .cmd or .bat file: an argument with a `"` in it cannot reach one unchanged' "S2 start $s"
    Test-Line 'detached with a quote: proc: failed to start program: `S` is a .cmd or .bat file: an argument with a `"` in it cannot reach one unchanged' "S2 start_detached $s"
}
$lines = @(& $X scripts $X "$T\none.cmd" | ForEach-Object { "$_" })
Test-Line 'quote: proc: failed to start program: `S` is not found' "S2 no such script"

# S7 (before: 2600 to 4700 ms and 9900 to 10600 ms)
$lines = @(& $X speed $X | ForEach-Object { "$_" })
Test-Line 'out: 3003000 out, 0 err, in time' "S7 stdout"
Test-Line 'err: 0 out, 3003000 err, in time' "S7 stderr"
Test-Line 'chatter: proc: timed out, in time true' "S7 the limit of a program that never stops writing"
Test-Line 'silent: proc: timed out, in time true' "S7 the limit of a silent program"

# S8
$lines = @(& $X outlive $X | ForEach-Object { "$_" })
Test-Line 'mid by its time limit: true' "S8"
Test-Line 'mid two levels down: true' "S8"
Test-Line 'mid by kill: started true' "S8"
foreach ($q in "limit", "deep", "kill") { Test-Line "${q}: detached true, ordinary false" "S8 $q" }

# S9: a program of that name beside ours (app\bin) and in the child's folder (work\sub) are both wrong
foreach ($s in "app\bin\rel", "work\rel", "work\bin\rel", "work\sub\rel", "work\sub\bin\rel", "work\sub\only_in_sub") { Copy-Item -LiteralPath $X "$T\$s.exe" }
"work" | Set-Content -LiteralPath "$T\work\folder.txt" -Encoding ascii
"sub" | Set-Content -LiteralPath "$T\work\sub\folder.txt" -Encoding ascii
$lines = @(& $X relative $X | ForEach-Object { "$_" })
Test-Line 'start ./rel in [sub]: the one in work, running in sub' "S9"
Test-Line 'start_rw ./rel in [sub]: the one in work, running in sub' "S9"
Test-Line 'start ./rel in []: the one in work, running in work' "S9"
Test-Line 'start_rw ./rel in []: the one in work, running in work' "S9"
Test-Line 'start bin/rel in [sub]: the one in work/bin, running in sub' "S9"
Test-Line 'start_rw bin/rel in [sub]: the one in work/bin, running in sub' "S9"
Test-Line 'run_args bin/rel: the one in work/bin, running in work' "S9"
Test-Line 'start_detached bin/rel in [sub]: true the one in work/bin, running in sub' "S9"
Test-Line 'start ./only_in_sub in [sub]: 0' "S9"
Pop-Location
if ($fail -eq 0) { Write-Output "PASS child_procs (Windows, $n checks)" }
exit $fail
