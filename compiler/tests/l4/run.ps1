# Windows twin of run.sh: fixes for known bugs (Dec 2026).
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$Hua = Join-Path $Root "hua.cmd"
$D = Join-Path $Root "compiler\tests\l4"
$T = Join-Path $Root "build\l4_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force }
New-Item -ItemType Directory -Force "$T\zf" | Out-Null
$fail = 0; $n = 0
function Ok($good, $what) { $script:n++; if (-not $good) { Write-Host "FAIL l4 (Windows): ${what}: exit $($script:rc): $((($script:out) | Select-Object -First 6) -join ' | ')"; $script:fail = 1 } }
function Build($name) { $script:out = @(& cmd /c "`"$Hua`" build `"$D\$name.hua`" -OutExe `"$T\$name.exe`" 2>&1" | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE; Ok ($rc -eq 0) "build $name.hua" }
function RunIn($dir, $line) { Push-Location -LiteralPath $dir; $script:out = @(& cmd /c "$line 2>&1" | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE; Pop-Location; $script:all = $script:out -join "`n" }

# files.zip takes regular files only
Build "zip_folder"
RunIn "$T\zf" "`"$T\zip_folder.exe`""
Ok ($rc -eq 0 -and $all.Contains("failed d: it is a folder, not a file") -and $all.Contains("left a zip: false")) "zip of a folder"
RunIn "$T\zf" "`"$T\zip_folder.exe`" NUL"
Ok ($all.Contains("bad NUL")) "zip of a device"

# files.zip says why it refuses a name
$out = @(& cmd /c "`"$Hua`" test `"$D\zip_names.hua`" 2>&1" | ForEach-Object { "$_" }); $rc = $LASTEXITCODE
Ok ($rc -eq 0) "zip_names.hua examples"

# httpd: a partly received request must not make step stop waiting
$env:HUA_PLUGIN_ROOT = Join-Path $Root "plugins"
$out = @(& cmd /c "`"$Hua`" run `"$Root\plugins\httpd\tests\idle.hua`" 2>&1" | ForEach-Object { "$_" }); $rc = $LASTEXITCODE; $all = $out -join "`n"
Remove-Item Env:\HUA_PLUGIN_ROOT
Ok ($rc -eq 0 -and $all.Contains("idle turns waited: true") -and $all.Contains("request completed: 1")) "a partly received request"

# build -Gui makes a windows program (PE subsystem 2, no console window) with the bundled compiler and with Visual Studio
function Subsystem($exe) { if (-not (Test-Path -LiteralPath $exe)) { return 0 }; $b = [IO.File]::ReadAllBytes($exe); $pe = [BitConverter]::ToInt32($b, 0x3C); return [BitConverter]::ToUInt16($b, $pe + 92) }
[IO.File]::WriteAllText("$T\g.hua", "rule main(sys)`n    sys.print(`"gui ok`")`nend`n")
$vw = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
$kinds = @(""); if (Test-Path -LiteralPath $vw) { $kinds += "msvc" }
$saved = $env:HUA_CC
foreach ($k in $kinds) {
    $env:HUA_CC = $k; $tag = if ($k) { $k } else { "default" }
    foreach ($g in @("-Gui", "")) {
        $exe = "$T\g_$tag$g.exe"
        $out = @(& cmd /c "`"$Hua`" build `"$T\g.hua`" -OutExe `"$exe`" $g 2>&1" | ForEach-Object { "$_" }); $rc = $LASTEXITCODE
        $want = if ($g) { 2 } else { 3 }
        $got = Subsystem $exe
        Ok ($rc -eq 0 -and $got -eq $want) "build $g ($tag compiler): subsystem $got, want $want"
        $said = @(& cmd /c "`"$exe`" 2>&1" | ForEach-Object { "$_" }) -join "`n"
        Ok ($said.Contains("gui ok")) "the program built with $g ($tag compiler) runs: $said"
    }
}
# a compiler Windows cannot run is refused, not handed to Windows to open ("Pick an app"); a .cmd is run
[IO.File]::WriteAllText("$T\shcc", "#!/bin/sh`n"); [IO.File]::WriteAllText("$T\shcc.txt", "x"); [IO.File]::WriteAllText("$T\okcc.cmd", "@echo ran okcc`r`n@exit /b 3`r`n")
foreach ($c in "$T\shcc", "$T\shcc.txt", "Get-Date") {
    $env:HUA_CC = $c
    $out = @(& cmd /c "`"$Hua`" build `"$T\g.hua`" -OutExe `"$T\no.exe`" 2>&1" | ForEach-Object { "$_" }); $rc = $LASTEXITCODE
    Ok ($rc -eq 1 -and ($out -join " ").Contains("which Windows cannot run")) "HUA_CC=$c"
}
$env:HUA_CC = "$T\okcc.cmd"
$out = @(& cmd /c "`"$Hua`" build `"$T\g.hua`" -OutExe `"$T\no.exe`" 2>&1" | ForEach-Object { "$_" }); $rc = $LASTEXITCODE
Ok ($rc -ne 0 -and ($out -join " ").Contains("ran okcc")) "HUA_CC=okcc.cmd"
$env:HUA_CC = $saved

# a grandchild outlives a normal finish; a timeout, kill, close or end of the program while the child runs ends the tree
Build "tree"
$td = "$T\tree"; New-Item -ItemType Directory -Force $td | Out-Null
Copy-Item "$T\tree.exe" "$td\t.exe"
Copy-Item "$T\tree.exe" "$td\tree.exe"
function Tree($mode, $name, [bool]$stays) {
    $line = "start /b .\t.exe grand $name.m"
    if ($stays) { $line += " & .\t.exe sleep" }
    return Start-Process -FilePath "$td\t.exe" -ArgumentList "$mode cmd /c `"$line`"" -WorkingDirectory $td -RedirectStandardOutput "$td\$name.out" -PassThru -WindowStyle Hidden
}
$live = @{ quiet = "run"; wait = "wait"; noclose = "wait_noclose"; closed = "close"; nowait = "nowait" }
$die = @{ timeout = "run_timeout"; kill = "kill"; closerun = "close"; exitrun = "nowait" }
$ps = @()
foreach ($k in $live.Keys) { $ps += Tree $live[$k] $k $false }
foreach ($k in $die.Keys) { $ps += Tree $die[$k] $k $true }
# the child is a Hooah program that started the grandchild itself, with run_args or start (each makes a tree of its own)
$nest = @{ nkill = @("kill", "nest"); ntimeout = @("run_timeout", "nest"); nclose = @("close", "nest"); nexit = @("nowait", "nest"); nskill = @("kill", "nest_start") }
foreach ($k in $nest.Keys) { $ps += Start-Process -FilePath "$td\t.exe" -ArgumentList "$($nest[$k][0]) `"$td\tree.exe`" $($nest[$k][1]) $k.m" -WorkingDirectory $td -RedirectStandardOutput "$td\$k.out" -PassThru -WindowStyle Hidden }
$killed = Tree "run" "killed" $true    # the program itself is ended while its child runs
Start-Sleep -Milliseconds 1500
Stop-Process -Id $killed.Id -Force
foreach ($p in $ps) { $null = $p.WaitForExit(60000) }
Start-Sleep -Seconds 10
$script:rc = 0
foreach ($k in $live.Keys) { $script:out = @(Get-Content "$td\$k.out"); Ok (Test-Path "$td\$k.m") "tree ${k}: the grandchild should have lived" }
foreach ($k in @($die.Keys) + @($nest.Keys) + "killed") { $script:out = @(Get-Content "$td\$k.out"); Ok (-not (Test-Path "$td\$k.m")) "tree ${k}: the grandchild should have been ended" }
foreach ($w in @(@("quiet", "run_args failed: false, quick: True"), @("timeout", "run_args failed: True"), @("wait", "state: done:0"), @("kill", "state: killed"))) {
    $script:out = @(Get-Content "$td\$($w[0]).out"); Ok (($out -join "`n") -like "*$($w[1])*") "tree $($w[0]): output"
}

# output redirected to a file is there while the program runs, and stays when it is killed
Build "out_file"
foreach ($how in "sleep", "busy") {
    $p = Start-Process -FilePath "$T\out_file.exe" -ArgumentList $how -RedirectStandardOutput "$T\$how.out" -PassThru -WindowStyle Hidden
    Start-Sleep -Seconds 2
    Stop-Process -Id $p.Id -Force; $null = $p.WaitForExit(60000)
    $script:rc = 0; $script:out = @(Get-Content "$T\$how.out")
    Ok (($out -join "|") -ceq "first line|second line") "a killed program's file ($how)"
}

# .fold over Ints costs a few times an `each` loop, not ten times
Build "fold_speed"
RunIn "$T" "`"$T\fold_speed.exe`""
Ok ($rc -eq 0 -and $all.Contains("same sum: true") -and $all.Contains("fold under 7 times each: True".ToLower())) "fold speed"

# a failing example is shown with the rule below it only when it is about that rule
[IO.File]::WriteAllText("$T\lbl.hua", ">> 1 + 1 == 3`nrule helper() Int`n    5`nend`n`n>> dbl(2) == 5`nrule other() Int`n    6`nend`n`nrule dbl(x Int) Int`n    x * 2`nend`n`n>> inc(1) == 3`nrule inc(x Int) Int`n    x + 1`nend`n`n>> (1) == 9`nrule dec(x Int) Int`n    x - 1`nend`n")
$out = @(& cmd /c "`"$Hua`" test `"$T\lbl.hua`" 2>&1" | ForEach-Object { "$_" }); $rc = $LASTEXITCODE; $all = $out -join "`n"
Ok ($all.Contains("line 1: got 2, expected 3") -and -not $all.Contains("rule helper") -and -not $all.Contains("rule other")) "an example that is not about the rule below it"
Ok ($all.Contains("  rule inc: x + 1") -and $all.Contains("  rule dec: x - 1")) "an example about the rule below it"

# files.append keeps what the file holds and does not rewrite it
Build "append"
New-Item -ItemType Directory -Force "$T\ap" | Out-Null
RunIn "$T\ap" "`"$T\append.exe`""
foreach ($w in "zero byte: true [65, 0, 66, 10, 120]", "bom: true [239, 187, 191, 65, 120]", "new file: true [`"one`", `"two`"]", "no folder: false", "big file: 300 quick: true") { Ok ($all.Contains($w)) "append: lacks [$w]" }
Remove-Item -LiteralPath "$T\ap" -Recurse -Force

# hua test <folder> and hua status go on after a file whose check writes a warning to stderr
New-Item -ItemType Directory -Force "$T\tf" | Out-Null
[IO.File]::WriteAllText("$T\tf\a.hua", "use path`n`n>> one() == 1`nrule one() Int`n    1`nend`n")
[IO.File]::WriteAllText("$T\tf\b.hua", ">> two() == 3`nrule two() Int`n    2`nend`n")
$out = @(& cmd /c "`"$Hua`" test `"$T\tf`" 2>&1" | ForEach-Object { "$_" }); $rc = $LASTEXITCODE; $all = $out -join "`n"
Ok ($rc -eq 1 -and $all.Contains("2 files, 1 FAIL (b.hua)") -and $all.Contains("got 2, expected 3")) "test <folder> with a warning in its first file"
$out = @(& cmd /c "`"$Hua`" status `"$T\tf`" 2>&1" | ForEach-Object { "$_" }); $rc = $LASTEXITCODE; $all = $out -join "`n"
Ok ($rc -eq 1 -and $all.Contains("tests: 2 files, 1 FAIL (b.hua)")) "status of a folder with a warning"

# a character Inter lacks comes from a font of the system, and only the font files that are needed are read
Build "sys_font_fallback"
$fd = "$T\lad\Microsoft\Windows\Fonts"; New-Item -ItemType Directory -Force $fd | Out-Null
RunIn $T "`"$T\sys_font_fallback.exe`" make `"$fd`""
Ok ($rc -eq 0) "two fonts for the next check"
$si = New-Object Diagnostics.ProcessStartInfo "$T\sys_font_fallback.exe", "draw"
$si.UseShellExecute = $false; $si.RedirectStandardInput = $true; $si.RedirectStandardOutput = $true; $si.EnvironmentVariables["LOCALAPPDATA"] = "$T\lad"
$p = [Diagnostics.Process]::Start($si); $all = $p.StandardOutput.ReadLine(); $p.Refresh(); $mb = [int]($p.PeakPagedMemorySize64 / 1MB)
$p.StandardInput.Close(); if (-not $p.WaitForExit(20000)) { $p.Kill() }
Ok ($all -eq "square true, missing true 0") "a font of the system: $all"
Ok ($mb -gt 0 -and $mb -lt 40) "a font of the system: $mb MB of memory"
Remove-Item -LiteralPath "$T\lad" -Recurse -Force

if ($fail -eq 0) { Write-Host "l4 (Windows): ok ($n checks)" }
exit $fail
