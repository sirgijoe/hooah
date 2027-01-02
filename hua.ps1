# Windows launcher:  hua.cmd <check|build|test|run> file.hua [-v] [-OutExe out.exe] [-Gui] [-- args for the program]
# Exit codes (all hua commands): 0 ok, 1 failed or refused, 2 usage error, 3 ambiguous / unknown symbol / incomplete result; `run` exits with the program's own code.
# `test` prints failures and one summary line, `-v` (or HUA_VERBOSE=1) adds a PASS line per example; `run` prints only the program's output, `-v` shows the build line on stderr. UNTESTED-WIN
# Written on Linux, not run on Windows yet. Arguments are parsed by hand from $args (no param block), because the
# PowerShell binder rejects a literal "--" as an ambiguous empty parameter.
# Each run uses its own work directory (removed at the end) and the runtime object is compiled once per
# key (hash of the runtime sources plus the compiler flags) in build\rt\<key>, so concurrent runs never share files.
$ErrorActionPreference = "Stop"
# Exact Windows CommandLineToArgvW quoting so PowerShell 5.1 never strips quotes or empty args when invoking native tools
function Format-WinArg([string]$Arg) {
    if ($null -eq $Arg -or $Arg.Length -eq 0) { return '""' }
    if ($Arg -notmatch '[\s"]') { return $Arg }
    $sb = New-Object System.Text.StringBuilder
    [void]$sb.Append('"')
    $bs = 0
    for ($ci = 0; $ci -lt $Arg.Length; $ci++) {
        $ch = $Arg[$ci]
        if ($ch -eq '\') { $bs++ }
        elseif ($ch -eq '"') {
            if ($bs -gt 0) { [void]$sb.Append('\', $bs * 2); $bs = 0 }
            [void]$sb.Append('\"')
        } else {
            if ($bs -gt 0) { [void]$sb.Append('\', $bs); $bs = 0 }
            [void]$sb.Append($ch)
        }
    }
    if ($bs -gt 0) { [void]$sb.Append('\', $bs * 2) }
    [void]$sb.Append('"')
    return $sb.ToString()
}
function Invoke-NativeExact([string]$Exe, [string[]]$ArgList, [switch]$CaptureStdout, [switch]$Inherit) {
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $Exe
    $psi.WorkingDirectory = (Get-Location).Path
    $psi.Arguments = (($ArgList | ForEach-Object { Format-WinArg $_ }) -join ' ')
    $psi.UseShellExecute = $false
    if (-not $Inherit) {
        $psi.RedirectStandardOutput = $true
        $psi.StandardOutputEncoding = [System.Text.Encoding]::UTF8
    }
    $p = [System.Diagnostics.Process]::Start($psi)
    if ($Inherit) {
        $p.WaitForExit()
        $script:NativeExitCode = $p.ExitCode
        return
    }
    if ($CaptureStdout) {
        $out = $p.StandardOutput.ReadToEnd()
        $p.WaitForExit()
        $script:NativeExitCode = $p.ExitCode
        return $out
    }
    while ($null -ne ($ln = $p.StandardOutput.ReadLine())) {
        Write-Output $ln
    }
    $p.WaitForExit()
    $script:NativeExitCode = $p.ExitCode
}
$usage = "usage: hua.cmd <check|build|test|run> file.hua [-v] [-OutExe out.exe] [-Gui] [check: --strict] [--allow-slow (test --fuzz, patch)] [-- args]   or   hua.cmd pin|trust <plugin folder>   or   hua.cmd toolchain [status|path]   or   hua.cmd outline|context|slice|impact|deps|search|rename|fm|fmt ...   or   hua.cmd help (every command with its flags)"
$all = @($args)
if ($env:HUA_LAUNCHER_ARGS) {
    $encRaw = $env:HUA_LAUNCHER_ARGS
    Remove-Item Env:HUA_LAUNCHER_ARGS -ErrorAction SilentlyContinue
    $colon = $encRaw.IndexOf(':')
    if ($colon -gt 0) {
        $cnt = [int]$encRaw.Substring(0, $colon)
        $rest = $encRaw.Substring($colon + 1)
        $decoded = @()
        if ($cnt -gt 0) {
            $hexParts = $rest.Split(';')
            for ($hi = 0; $hi -lt $cnt -and $hi -lt $hexParts.Count; $hi++) {
                $hx = $hexParts[$hi]
                if ($hx.Length -eq 0) {
                    $decoded += ""
                } else {
                    $bytes = New-Object byte[] ($hx.Length / 2)
                    for ($bi = 0; $bi -lt $bytes.Length; $bi++) {
                        $bytes[$bi] = [Convert]::ToByte($hx.Substring($bi * 2, 2), 16)
                    }
                    $decoded += [System.Text.Encoding]::UTF8.GetString($bytes)
                }
            }
        }
        $all = @($decoded)
    }
}

# --allow-slow (test and patch only, before any `--`): fuzz step-limit hits from slow recursion become WARN (HUA_FUZZ_ALLOW_SLOW=1); loops still FAIL
$dd = [array]::IndexOf($all, "--"); $kept = @(); $slowSeen = $false
$allowSlowCmd = ($all.Count -ge 1 -and [string]$all[0] -ne "run")
# --timings (check and test, before any `--`): one last line `timings: parse N check N codegen N [cc N run N] ms` (F1)
$timingCmd = ($all.Count -ge 1 -and @("check", "test") -contains [string]$all[0])
# --strict (check only, before any `--`; group 24, D4): a warning makes check exit 1 (UNTESTED-WIN)
$checkCmd = ($all.Count -ge 1 -and [string]$all[0] -eq "check"); $CheckStrict = $false
for ($k = 0; $k -lt $all.Count; $k++) { if ($allowSlowCmd -and [string]$all[$k] -eq "--allow-slow" -and ($dd -lt 0 -or $k -lt $dd)) { $env:HUA_FUZZ_ALLOW_SLOW = "1"; $slowSeen = $true } elseif ($timingCmd -and [string]$all[$k] -eq "--timings" -and ($dd -lt 0 -or $k -lt $dd)) { $env:HUA_TIMINGS = "1" } elseif ($checkCmd -and [string]$all[$k] -ceq "--strict" -and ($dd -lt 0 -or $k -lt $dd)) { $CheckStrict = $true } else { $kept += $all[$k] } }
function Write-HuaTimings([string]$GenCPath, [string]$Extra) {   # F1
    if ($env:HUA_TIMINGS -ne "1") { return }
    $tl = "parse ? check ? codegen ?"
    if (Test-Path -LiteralPath "$GenCPath.timings") { $tl = (Get-Content -LiteralPath "$GenCPath.timings" -Raw).Trim() }
    if ($Extra) { $tl = "$tl $Extra" }
    Write-Host "timings: $tl ms"
}
$all = @($kept)
# patch: fuzz faults are WARN unless --strict (HUA_FUZZ_SOFT=1); a loop that never ends always FAILs
if ($all.Count -ge 1 -and [string]$all[0] -eq "patch") { if ($all -contains "--strict") { Remove-Item Env:HUA_FUZZ_SOFT -ErrorAction SilentlyContinue } else { $env:HUA_FUZZ_SOFT = "1" } }
# patch output is compact by default, as in hua.sh: no PASS line per example; the counts, fuzz, diff and warning lines and the result line
# stay, and a rejected patch starts with `PATCH REJECTED` and shows the `>>` line of each failing example under its FAIL line. `--verbose`
# (patch only; taken out here, never as the value of --line, --body-file, --entry, --root, --batch or --delete) gives the full old output. UNTESTED-WIN
$PatchVerbose = $false
if ($all.Count -ge 1 -and [string]$all[0] -eq "patch") {
    $pk = @(); $pv = 0
    foreach ($w in $all) {
        $ws = [string]$w
        if ($pv -gt 0) { $pv--; $pk += $w; continue }
        if ($ws -ceq "--verbose") { $PatchVerbose = $true; continue }
        if ($ws -ceq "--line") { $pv = 2 } elseif (@("--body-file", "--entry", "--root", "--batch", "--delete") -ccontains $ws) { $pv = 1 }
        $pk += $w
    }
    $all = @($pk)
}
# compact patch output: the test run's output with `  file:line: >> call` under each FAIL line of an example (a short `>> (args) == v` gets the
# rule's name in front); the patched file's line is read from its staged copy. Same as hua_patch_calls in hua.sh. UNTESTED-WIN
function Add-HuaPatchCalls([string]$Text, [string]$EntryPath, [string]$StagePath, [string]$ManifestPath) {
    $map = @{}; $byName = @{}; $pairs = @()
    if ($ManifestPath -and (Test-Path -LiteralPath $ManifestPath)) {
        foreach ($l in [System.IO.File]::ReadAllLines($ManifestPath)) { $p = $l.Split("`t"); if ($p.Count -ge 2 -and $p[0] -and $p[1]) { $pairs += ,@($p[1], $p[0]) } }
    }
    if ($EntryPath -and $StagePath -and (Test-Path -LiteralPath $StagePath)) { $pairs += ,@($EntryPath, $StagePath) }
    foreach ($pr in $pairs) {
        $map[$pr[0]] = $pr[1]; $b = [System.IO.Path]::GetFileName($pr[0])
        if ($byName.ContainsKey($b)) { $byName[$b] = "" } else { $byName[$b] = $pr[1] }
    }
    $edir = if ($EntryPath) { Split-Path -Parent $EntryPath } else { "." }
    $lines = @($Text -split "\r?\n")
    if ($lines.Count -gt 0 -and $lines[$lines.Count - 1] -eq "") { $lines = @($lines | Select-Object -First ($lines.Count - 1)) }
    $sb = New-Object System.Text.StringBuilder
    foreach ($line in $lines) {
        [void]$sb.Append($line + "`n")
        if (-not $line.StartsWith("FAIL ")) { continue }
        $s = $line.Substring(5); $i = $s.IndexOf(": "); if ($i -lt 0) { continue }
        $f = $s.Substring(0, $i); $w = @($s.Substring($i + 2).Split(" "))
        # `FAIL file: rule line N: ..` (short form) or `FAIL file: line N: ..` (full form)
        $at = if ($w.Count -ge 2 -and $w[0] -ceq "line") { 0 } else { 1 }
        if ($w.Count -lt ($at + 2) -or $w[$at] -cne "line") { continue }
        $ln = $w[$at + 1].TrimEnd(":"); if ($ln -notmatch '^\d+$') { continue }
        $p = ""
        if ($map.ContainsKey($f)) { $p = $map[$f] }
        elseif ($byName.ContainsKey([System.IO.Path]::GetFileName($f)) -and $byName[[System.IO.Path]::GetFileName($f)]) { $p = $byName[[System.IO.Path]::GetFileName($f)] }
        elseif (Test-Path -LiteralPath $f -PathType Leaf) { $p = $f }
        elseif (Test-Path -LiteralPath (Join-Path $edir $f) -PathType Leaf) { $p = Join-Path $edir $f }
        if (-not $p) { continue }
        $src = [System.IO.File]::ReadAllLines($p); $n = [int]$ln
        if ($n -lt 1 -or $n -gt $src.Count) { continue }
        $ex = $src[$n - 1].Trim()
        if (-not $ex.StartsWith(">>")) { continue }
        $ex = $ex.Substring(2).Trim()
        if ($ex.StartsWith("(")) { $ex = $w[0] + $ex }
        [void]$sb.Append("  ${f}:${ln}: >> $ex`n")
    }
    return $sb.ToString()
}
# hua.cmd toolchain: fetch the bundled C compiler (zig cc) once; see tools\toolchain.ps1.
if ($all.Count -ge 1 -and [string]$all[0] -eq "toolchain") {
    $tcScript = Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Path) "tools\toolchain.ps1"
    if ($all.Count -gt 1) { & $tcScript ([string]$all[1]) } else { & $tcScript }
    exit $LASTEXITCODE
}
# source tools: hua fmt, outline, impact, context, fm, search, deps, slice, rename, new, diagnose; help, --help, -h print every command (search, deps, slice, rename, new, diagnose, help: UNTESTED-WIN)
# hua.cmd pack: a Windows folder, a Linux folder and a macOS app (tools\pack.hua), as in hua.sh.
if ($all.Count -ge 1 -and [string]$all[0] -eq "pack") {
    $Root = Split-Path -Parent $MyInvocation.MyCommand.Path
    . (Join-Path $Root "tools\toolchain.lib.ps1")
    $kind = "override"; $cc = $null
    if (-not $env:HUA_CC -or $env:HUA_CC -ieq "zig") {
        $cc = Get-HuaTcZig
        if ($cc) { $kind = "bundled"; if (-not $env:ZIG_GLOBAL_CACHE_DIR) { $env:ZIG_GLOBAL_CACHE_DIR = Join-Path (Get-HuaTcDir) "zig-cache" } }
    } else { $found = Get-Command $env:HUA_CC -ErrorAction SilentlyContinue; if ($found) { $cc = $found.Source } }
    if (-not $cc) { [Console]::Error.WriteLine("hua pack: needs the bundled C compiler (run: hua.cmd toolchain) or HUA_CC naming a gcc-style one"); exit 1 }
    $rest = @($all | Select-Object -Skip 1)
    if (-not $env:CCC_OVERRIDE_OPTIONS) { $env:CCC_OVERRIDE_OPTIONS = "# +-fbracket-depth=2048" }   # as in tools/cc.sh
    & powershell -NoProfile -ExecutionPolicy Bypass -File $MyInvocation.MyCommand.Path run (Join-Path $Root "tools\pack.hua") $Root $kind $cc @rest
    exit $LASTEXITCODE
}
if ($all.Count -ge 1 -and @("fmt", "outline", "impact", "context", "fm", "search", "deps", "slice", "rename", "new", "diagnose", "lsp", "help", "--help", "-h") -contains [string]$all[0]) {
    $HuaTool = Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Path) "bin\hua.exe"
    if (-not (Test-Path -LiteralPath $HuaTool)) { [Console]::Error.WriteLine("Missing $HuaTool. Run .\bootstrap.cmd first."); exit 1 }
    & $HuaTool @all
    exit $LASTEXITCODE
}
# status [folder] (A10): bin\hua.exe's summary lines, then `test <folder>` as `tests:` (its failure lines, at most 8); exit 1 only when a test fails. Same as hua.sh. UNTESTED-WIN
if ($all.Count -ge 1 -and [string]$all[0] -eq "status") {
    $HuaTool = Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Path) "bin\hua.exe"
    if (-not (Test-Path -LiteralPath $HuaTool)) { [Console]::Error.WriteLine("Missing $HuaTool. Run .\bootstrap.cmd first."); exit 1 }
    $sr = @()
    if ($all.Count -eq 3 -and (@("--recursive", "-r") -contains [string]$all[2])) { $sr = @("--recursive"); $all = @($all[0], $all[1]) }
    if ($all.Count -gt 2) { [Console]::Error.WriteLine("usage: hua status [folder] [--recursive]"); exit 2 }
    $sd = if ($all.Count -eq 2) { [string]$all[1] } else { "." }
    & $HuaTool status $sd
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    $env:HUA_TEST_HINT = "0"   # group 15c: no `hua diagnose` hint under status
    $ErrorActionPreference = "Continue"   # a warning on stderr is not the end of the run (see test <folder>)
    $o = @(& powershell -NoProfile -ExecutionPolicy Bypass -File $MyInvocation.MyCommand.Path test $sd @sr 2>&1 | ForEach-Object { "$_" })
    $src = $LASTEXITCODE
    Remove-Item Env:HUA_TEST_HINT -ErrorAction SilentlyContinue
    if ($o.Count -gt 1) { $o[0..($o.Count - 2)] | Select-Object -First 8 | ForEach-Object { Write-Host $_ } }
    $last = if ($o.Count -ge 1) { [string]$o[$o.Count - 1] } else { "" }
    $ix = $last.IndexOf(": "); if ($ix -ge 0) { $last = $last.Substring($ix + 2) }
    Write-Host "tests: $last"
    if ($last -like "no .hua files with examples*") { exit 0 }
    exit $src
}
# patch --no-test, and patch --delete <rule> (B5, runs no tests; --delete UNTESTED-WIN): straight to bin\hua.exe
if ($all.Count -ge 2 -and [string]$all[0] -eq "patch" -and (($all -contains "--no-test") -or ($all -contains "--delete"))) {
    $HuaTool = Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Path) "bin\hua.exe"
    if (-not (Test-Path -LiteralPath $HuaTool)) { [Console]::Error.WriteLine("Missing $HuaTool. Run .\bootstrap.cmd first."); exit 1 }
    & $HuaTool @all
    exit $LASTEXITCODE
}
if ($all.Count -eq 0) { [Console]::Error.WriteLine($usage); exit 2 }
$Command = [string]$all[0]
if (@("check", "build", "test", "run", "pin", "trust", "patch") -notcontains $Command) {
    # bin\hua.exe handles `version`, `help`, and unknown commands with a `did you mean` line (1.9).
    $HuaTool = Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Path) "bin\hua.exe"
    if (Test-Path -LiteralPath $HuaTool) { & $HuaTool @all; exit $LASTEXITCODE }
    [Console]::Error.WriteLine("hua: unknown command '$Command'"); [Console]::Error.WriteLine($usage); exit 2
}
if ($all.Count -lt 2) { [Console]::Error.WriteLine($usage); exit 2 }
# group 20 (F4-F6): check, build, test, pin and trust take one file (test: or one folder) and only their own flags, in any order; any other
# word is exit 2 with the command's usage line (it used to be ignored). `run`: the words after the file go to the program. Same table as hua.sh. UNTESTED-WIN
$StrictVerbose = $false
if (@("check", "build", "test", "pin", "trust") -contains $Command) {
    # B5: usage and unknown-flag text come from the compiler's one flag list (`hua flag-usage`), the same for hua.sh.
    $HuaFlags = Join-Path $PSScriptRoot "bin\hua.exe"
    function Get-Su { if (Test-Path -LiteralPath $HuaFlags) { "$(& $HuaFlags flag-usage $Command)" } else { "usage: hua $Command" } }
    $sw = if ($Command -eq "pin" -or $Command -eq "trust") { "folder" } else { "file" }
    $np = 0; $p1 = ""; $sfz = $false; $src = $false; $sdd = $false; $sKept = @($Command)
    for ($k = 1; $k -lt $all.Count; $k++) {
        $w = [string]$all[$k]
        if (-not $sdd) {
            if ($w -ceq "--") { $sdd = $true; $sKept += $w; continue }
            if ($w -ceq "-v" -or $w -ceq "--verbose") { $StrictVerbose = $true; continue }   # taken out here, as hua.sh does, so `test <folder> -v` is the folder form
            if ($Command -eq "test" -and $w -ceq "--fuzz") { $sfz = $true; $sKept += $w; continue }
            if ($Command -eq "test" -and ($w -ceq "--recursive" -or $w -ceq "-r")) { $src = $true; $sKept += $w; continue }
            if ($Command -eq "build" -and $w -ieq "-Gui") { $sKept += $w; continue }
            if ($Command -eq "build" -and ($w -ieq "-OutExe" -or $w -ieq "-o")) {
                if ($k + 1 -ge $all.Count) { [Console]::Error.WriteLine("hua build: $w needs a file name"); [Console]::Error.WriteLine((Get-Su)); exit 2 }
                $sKept += $w; $sKept += $all[$k + 1]; $k++; continue
            }
            if ($w.Length -gt 1 -and $w.StartsWith("-")) { if (Test-Path -LiteralPath $HuaFlags) { & $HuaFlags flag-usage $Command $w } else { [Console]::Error.WriteLine("hua ${Command}: unknown flag ``$w``") }; exit 2 }
        }
        $np++; $sKept += $w
        if ($np -eq 1) { $p1 = $w; continue }
        [Console]::Error.WriteLine("hua ${Command}: one $sw at a time; ``$w`` is an extra argument (run hua $Command once for each $sw)"); [Console]::Error.WriteLine((Get-Su)); exit 2
    }
    if ($np -lt 1) { [Console]::Error.WriteLine((Get-Su)); exit 2 }
    if ($slowSeen -and -not $sfz) { [Console]::Error.WriteLine("hua ${Command}: ``--allow-slow`` is only for ``test --fuzz`` and ``patch``"); [Console]::Error.WriteLine((Get-Su)); exit 2 }
    if ($Command -eq "test" -and (Test-Path -LiteralPath $p1 -PathType Container)) {
        if ($sfz) { [Console]::Error.WriteLine("hua test: ``--fuzz`` takes a file, not a folder"); [Console]::Error.WriteLine((Get-Su)); exit 2 }
    } elseif ($src) { [Console]::Error.WriteLine("hua ${Command}: ``--recursive`` is for a folder"); [Console]::Error.WriteLine((Get-Su)); exit 2 }
    $all = @($sKept)
}
if ($Command -eq "pin" -or $Command -eq "trust") {   # hua pin <plugin folder>: record the current hash of each file plugin.json lists; hua trust <folder>: allow a native plugin you added (plugins\TRUSTED.json). UNTESTED-WIN
    $HuaPin = Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Path) "bin\hua.exe"
    if (-not (Test-Path -LiteralPath $HuaPin)) { [Console]::Error.WriteLine("Missing $HuaPin. Run .\bootstrap.cmd first."); exit 1 }
    if (-not (Test-Path -LiteralPath $all[1] -PathType Container)) { [Console]::Error.WriteLine("hua: no such plugin folder: $($all[1])"); exit 1 }
    & $HuaPin $Command (Resolve-Path -LiteralPath $all[1]).Path
    exit $LASTEXITCODE
}
# test <folder> [--recursive|-r]: `hua test` on every .hua file with `>>` examples that `bin\hua.exe testlist` lists (the folder itself; with --recursive
# its subfolders too, the module-roots design 2.7); the output of each failing file (at most 5 lines, without its own summary), then one summary line.
# A used module that is itself in the list runs its examples only in its own run (HUA_TEST_LISTED). The files without examples are checked (B74).
# Exit 1 when one fails or does not compile, or none has examples. Same as hua.sh.
$TestRec = $false
if ($Command -eq "test" -and $all.Count -eq 3 -and (@("--recursive", "-r") -contains [string]$all[2]) -and (Test-Path -LiteralPath ([string]$all[1]) -PathType Container)) { $TestRec = $true; $all = @($all[0], $all[1]) }
if ($Command -eq "test" -and $all.Count -eq 3 -and (@("--recursive", "-r") -contains [string]$all[1]) -and (Test-Path -LiteralPath ([string]$all[2]) -PathType Container)) { $TestRec = $true; $all = @($all[0], $all[2]) }
if ($Command -eq "test" -and $all.Count -eq 2 -and (Test-Path -LiteralPath ([string]$all[1]) -PathType Container)) {
    $D = ([string]$all[1]).TrimEnd('\', '/'); if (-not $D) { $D = [string]$all[1] }
    $HuaTool = Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Path) "bin\hua.exe"
    if (-not (Test-Path -LiteralPath $HuaTool)) { [Console]::Error.WriteLine("Missing $HuaTool. Run .\bootstrap.cmd first."); exit 1 }
    $tlArgs = @("testlist", $D); if ($TestRec) { $tlArgs += "--recursive" }
    $prevEap = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    # stderr is taken as records and turned back into text: `2>file` writes a note there as a PowerShell error
    $tlOut = @(& $HuaTool @tlArgs 2>&1)
    $tlRc = $LASTEXITCODE
    $ErrorActionPreference = $prevEap
    $rels = @($tlOut | Where-Object { $_ -isnot [System.Management.Automation.ErrorRecord] } | ForEach-Object { "$_" } | Where-Object { $_ -ne "" })
    $notes = @($tlOut | Where-Object { $_ -is [System.Management.Automation.ErrorRecord] } | ForEach-Object { $_.Exception.Message } | Where-Object { $_ -ne "" })
    $bareArgs = @($tlArgs) + "--no-examples"
    $ErrorActionPreference = "Continue"
    $bare = @(& $HuaTool @bareArgs 2>$null | ForEach-Object { "$_" } | Where-Object { $_ -ne "" })
    $ErrorActionPreference = $prevEap
    # exit 1 with nothing but notes is a folder with no tests: the summary line below says so
    $onlyNotes = @($notes | Where-Object { -not $_.StartsWith("note: ") }).Count -eq 0
    if ($tlRc -ne 0 -and -not ($tlRc -eq 1 -and ($bare.Count -gt 0 -or $onlyNotes))) { $notes | ForEach-Object { [Console]::Error.WriteLine($_) }; exit $tlRc }
    $listFile = [System.IO.Path]::GetTempFileName()
    Set-Content -LiteralPath $listFile -Value @($rels | ForEach-Object { Join-Path $D ($_ -replace '/', '\') }) -Encoding UTF8
    $self = $MyInvocation.MyCommand.Path; $n = 0; $failed = @(); $skip = 0; $hf = ""; $hint0 = $env:HUA_TEST_HINT; $env:HUA_TEST_HINT = "0"
    if (-not $TestRec) { $skip = $bare.Count }
    $env:HUA_TEST_LISTED = $listFile
    $ErrorActionPreference = "Continue"   # under Stop, Windows PowerShell ends the whole run at the first line a test writes to stderr (a warning)
    foreach ($r in $rels) {
        $fp = Join-Path $D ($r -replace '/', '\')
        $n++
        $o = @(& powershell -NoProfile -ExecutionPolicy Bypass -File $self test $fp 2>&1 | ForEach-Object { "$_" })
        if ($LASTEXITCODE -eq 0) { continue }
        $failed += $r
        if (-not $hf -and (($o -join "`n") -match '(?m)^\d+ examples?: \d+ passed, [1-9]\d* failed\r?$')) { $hf = $fp }
        $o | Where-Object { $_ -notmatch '^(PASS |\d+ examples?: )' } | Select-Object -First 5 | ForEach-Object { Write-Host $_ }
    }
    foreach ($r in $bare) {
        $o = @(& powershell -NoProfile -ExecutionPolicy Bypass -File $self check (Join-Path $D ($r -replace '/', '\')) 2>&1 | ForEach-Object { "$_" })
        if ($LASTEXITCODE -eq 0) { continue }
        $n++; $failed += $r
        $o | Select-Object -First 5 | ForEach-Object { Write-Host $_ }
    }
    $ErrorActionPreference = $prevEap
    Remove-Item Env:HUA_TEST_LISTED -ErrorAction SilentlyContinue; Remove-Item -LiteralPath $listFile -ErrorAction SilentlyContinue
    if ($hint0) { $env:HUA_TEST_HINT = $hint0 } else { Remove-Item Env:HUA_TEST_HINT -ErrorAction SilentlyContinue }
    $notes | ForEach-Object { Write-Host $_ }
    $sk = if ($skip -gt 0) { " ($skip without examples)" } else { "" }
    if ($n -eq 0) { Write-Host "test ${D}: no .hua files with examples$sk"; exit 1 }
    if ($failed.Count -eq 0) { Write-Host "test ${D}: $n files pass$sk"; exit 0 }
    Write-Host "test ${D}: $n files, $($failed.Count) FAIL ($($failed -join ', '))$sk"
    if ($hf -and $env:HUA_TEST_HINT -ne "0") { Write-Host "hint: run hua diagnose $hf to group failures by rule" }   # group 15c: once, the last line
    exit 1
}
$OutExe = ""; $Gui = $false; $Fuzz = $false; $PassArgs = @(); $Verbose = [bool]($env:HUA_VERBOSE -and $env:HUA_VERBOSE -ne "0")
if ($StrictVerbose) { $Verbose = $true }
if ($Command -ne "patch") {   # -v / --verbose before the file name (also between --fuzz and it): same as after it
    $k = 1
    while ($k -lt $all.Count -and ([string]$all[$k] -ceq "-v" -or [string]$all[$k] -eq "--verbose" -or ($Command -eq "test" -and [string]$all[$k] -eq "--fuzz"))) {
        if ([string]$all[$k] -eq "--fuzz") { $k++ } else { $Verbose = $true; $all = @($all[0..($k - 1)] + $(if ($k + 1 -lt $all.Count) { $all[($k + 1)..($all.Count - 1)] } else { @() })) }
    }
    if ($all.Count -lt 2) { [Console]::Error.WriteLine($usage); exit 2 }
}
$IsPatchBatch = ($Command -eq "patch") -and ($all -contains "--batch")
if ($Command -eq "test" -and [string]$all[1] -eq "--fuzz") {
    if ($all.Count -lt 3) { [Console]::Error.WriteLine($usage); exit 2 }
    $Fuzz = $true; $EntryHua = $all[2]; $i = 3
} elseif ($IsPatchBatch -and [string]$all[1] -eq "--batch") {
    $EntryHua = ""; $i = 1
} else {
    $EntryHua = $all[1]; $i = 2
}
while ($i -lt $all.Count) {
    $a = [string]$all[$i]
    if ($a -eq "--") { if ($i + 1 -lt $all.Count) { $PassArgs = @($all[($i + 1)..($all.Count - 1)]) }; break }
    elseif ($Command -eq "build" -and ($a -ieq "-OutExe" -or $a -eq "-o")) { if ($i + 1 -ge $all.Count) { [Console]::Error.WriteLine("hua: $a needs a file name"); exit 2 }; $OutExe = [string]$all[$i + 1]; $i += 2 }
    elseif ($Command -eq "build" -and $a -ieq "-Gui") { $Gui = $true; $i++ }   # run: -o and -Gui belong to the program (group 20)
    elseif ($Command -ne "run" -and ($a -ceq "-v" -or $a -eq "--verbose")) { $Verbose = $true; $i++ }
    elseif ($a -eq "--fuzz" -and $Command -eq "test") { $Fuzz = $true; $i++ }
    else { $PassArgs = @($all[$i..($all.Count - 1)]); break }   # no "--": everything left goes to the program
}

$RepoRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$HuaExe = Join-Path $RepoRoot "bin\hua.exe"
$RtDir = Join-Path $RepoRoot "compiler\runtime"
if (-not (Test-Path -LiteralPath $HuaExe)) { [Console]::Error.WriteLine("Missing $HuaExe. Run .\bootstrap.cmd first."); exit 1 }
if ($EntryHua -ne "") {
    if (-not (Test-Path -LiteralPath $EntryHua)) { [Console]::Error.WriteLine("hua: no such file: $EntryHua"); exit 1 }
    $EntryAbs = (Resolve-Path -LiteralPath $EntryHua).Path
    $Stem = [System.IO.Path]::GetFileNameWithoutExtension($EntryAbs)
} else {
    $EntryAbs = ""
    $Stem = "batch"
}
if (($Command -eq "patch" -and $PatchVerbose) -or ($Command -eq "test" -and $Verbose)) { $env:HUA_TEST_VERBOSE = "1" } elseif ($Command -eq "patch") { Remove-Item Env:HUA_TEST_VERBOSE -ErrorAction SilentlyContinue }   # patch: PASS lines only with --verbose
$Mode = if ($Command -eq "test" -and $Fuzz) { "fuzz" } elseif ($Command -eq "check") { "check" } elseif ($Command -eq "test") { "test" } else { "build" }
$Work = Join-Path ([System.IO.Path]::GetTempPath()) ("hua." + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force -Path $Work | Out-Null
$code = 1
$StageHua = Join-Path $Work "$Stem.patched.hua"
$StageManifest = Join-Path $Work "batch.manifest"
$StageInfo = ""
try {
  do {
    $GenC = Join-Path $Work "$Stem.gen.c"
    if ($Command -eq "patch") {
        $pArgs = @("patch")
        for ($pi = 1; $pi -lt $all.Count; $pi++) {
            $pa = [string]$all[$pi]
            if ($pa -eq "--stdin") {
                $bodyPath = Join-Path $Work "body.hua"
                $inStream = [Console]::OpenStandardInput()
                $ms = New-Object System.IO.MemoryStream
                $inStream.CopyTo($ms)
                [System.IO.File]::WriteAllBytes($bodyPath, $ms.ToArray())
                $ms.Dispose()
                $pArgs += @("--body-file", $bodyPath)
            } elseif ($pi -eq 1 -and $EntryAbs -ne "") {
                $pArgs += $EntryAbs
            } else {
                $pArgs += $pa
            }
        }
        $pArgs += @("--stage-c", $GenC, "--stage-hua", $StageHua, "--stage-manifest", $StageManifest)
        $StageInfo = (Invoke-NativeExact $HuaExe $pArgs -CaptureStdout).Trim()
        if ($script:NativeExitCode -ne 0) { if ($StageInfo) { Write-Host $StageInfo }; $code = $script:NativeExitCode; break }
    } else {
        $UseSplit = (($Command -eq "run" -or $Command -eq "test") -and $Mode -ne "fuzz" -and $env:HUA_SPLIT -ne "0")
        if ($Command -eq "run" -or $Command -eq "test" -or $Command -eq "check") {   # the "compiled ..." line is build chatter: gone unless -v, then on stderr
            if ($Verbose -and $Command -ne "check") {
                if ($UseSplit) { & $HuaExe $Mode $EntryAbs $GenC "--split" | ForEach-Object { [Console]::Error.WriteLine($_) } }
                else { & $HuaExe $Mode $EntryAbs $GenC | ForEach-Object { [Console]::Error.WriteLine($_) } }
            } else {
                if ($Command -eq "check") { $env:HUA_WARN_COUNT = "1"; if ($CheckStrict) { $env:HUA_WARN_ALL = "1" } }
                if ($UseSplit) { & $HuaExe $Mode $EntryAbs $GenC "--split" | Out-Null }
                else { & $HuaExe $Mode $EntryAbs $GenC | Out-Null }
                Remove-Item Env:HUA_WARN_COUNT -ErrorAction SilentlyContinue; Remove-Item Env:HUA_WARN_ALL -ErrorAction SilentlyContinue
            }   # group 26: --strict prints every warning (UNTESTED-WIN)
        } else {
            & $HuaExe $Mode $EntryAbs $GenC
        }
        if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE; break }
    }
    if ($Command -eq "check") {   # group 24 (D4): "cleanly" only when no warning was printed; --strict makes a warning exit 1 (UNTESTED-WIN)
        $nw = 0; if (Test-Path -LiteralPath "$GenC.warnings") { [int]::TryParse((Get-Content -LiteralPath "$GenC.warnings" -Raw).Trim(), [ref]$nw) | Out-Null }
        $ws = if ($nw -eq 1) { "warning" } else { "warnings" }
        if ($nw -eq 0) { Write-Host "OK: $EntryHua checked cleanly"; $code = 0 }
        elseif ($CheckStrict) { Write-Host "FAIL: $EntryHua checked, with $nw $ws (--strict: warnings fail)"; $code = 1 }
        else { Write-Host "OK: $EntryHua checked, with $nw $ws"; $code = 0 }
        Write-HuaTimings $GenC ""; break
    }
    $SwCc = [System.Diagnostics.Stopwatch]::StartNew()

    $EntryRaw = if ($EntryAbs -ne "") { Get-Content -Raw -Encoding UTF8 -LiteralPath $EntryAbs } else { "" }
    $IsGuiBuild = ($Command -eq "build") -and ($Gui -or ($EntryRaw -match "(?m)^\s*use\s+ui\b"))
    $LinkExtra = if ($IsGuiBuild) { "/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup" } else { "" }

    # C compiler (zig fallback UNTESTED-WIN unless cached): HUA_CC=msvc forces Visual Studio; HUA_CC=<program> uses that
    # gcc/clang-style compiler; else the bundled zig cc (hua.cmd toolchain); else Visual Studio, as before.
    . (Join-Path $RepoRoot "tools\toolchain.lib.ps1")
    $CcKind = "msvc"; $CcPath = $null; $CcPre = @(); $CcId = "msvc"
    if ($env:HUA_CC -and $env:HUA_CC -ieq "zig") {
        $zig = Get-HuaTcZig
        if (-not $zig) { [Console]::Error.WriteLine("hua: HUA_CC is set to 'zig', but the bundled toolchain is not installed (run: hua.cmd toolchain)"); $code = 1; break }
        $p = Get-HuaTcPin; $CcKind = "gnu"; $CcPath = $zig; $CcPre = @("cc"); $CcId = "zig-$($p.Version)-$($p.Sha)"
    }
    elseif ($env:HUA_CC -and $env:HUA_CC -ine "msvc") {
        $cc = Get-Command $env:HUA_CC -ErrorAction SilentlyContinue
        if (-not $cc) { [Console]::Error.WriteLine("hua: HUA_CC is set to '$($env:HUA_CC)', which is not a program on this machine"); $code = 1; break }
        if ($cc.CommandType -ne "Application" -or [IO.Path]::GetExtension($cc.Source) -notin ".exe", ".com", ".cmd", ".bat") {   # PowerShell would ask Windows to open it: a "Pick an app" window for each file compiled
            [Console]::Error.WriteLine("hua: HUA_CC is set to '$($env:HUA_CC)', which Windows cannot run; name an .exe, .com, .cmd or .bat file"); $code = 1; break
        }
        $CcKind = "gnu"; $CcPath = $cc.Source; $CcId = "override:$CcPath"
    }
    elseif (-not $env:HUA_CC) {
        $zig = Get-HuaTcZig
        if ($zig) { $p = Get-HuaTcPin; $CcKind = "gnu"; $CcPath = $zig; $CcPre = @("cc"); $CcId = "zig-$($p.Version)-$($p.Sha)" }
    }

    # Cached objects are moved in without -Force: when two runs compile the same one, the first stays (a replacing move deletes it first, under the other run's linker).
    # keyed runtime object: one compile per (runtime sources + flags); dev (`test` / `patch`) uses -O0 / /Od for fast turnaround
    $OptGnu = if ($Command -eq "test" -or $Command -eq "patch") { "-O0" } else { "-O2" }
    $OptMsvc = if ($Command -eq "test" -or $Command -eq "patch") { "/Od" } else { "/O2" }
    $Flags = if ($CcKind -eq "gnu") { "-std=gnu11 $OptGnu -ffp-contract=off -ffunction-sections -fdata-sections -falign-functions=32 -w $CcId" } else { "/nologo /W3 $OptMsvc /bigobj /Gy /Gw /std:c11" }
    $sb = New-Object System.Text.StringBuilder
    foreach ($n in "hua_rt.c", "hua_rt.h", "hua_plugin.h", "hua_font_data.h", "stb_truetype.h", "hua_case_table.h", "hua_observe.h", "hua_math.h", "hua_a11y.h") {
        [void]$sb.Append([BitConverter]::ToString([Security.Cryptography.SHA256]::Create().ComputeHash([IO.File]::ReadAllBytes((Join-Path $RtDir $n)))).Replace("-", ""))
    }
    [void]$sb.Append($Flags)
    $sha = [System.Security.Cryptography.SHA256]::Create()
    $Key = ([System.BitConverter]::ToString($sha.ComputeHash([System.Text.Encoding]::UTF8.GetBytes($sb.ToString()))) -replace "-", "").Substring(0, 16)
    $RtCache = Join-Path $RepoRoot "build\rt\$Key"
    $RtObj = Join-Path $RtCache $(if ($CcKind -eq "gnu") { "hua_rt.o" } else { "hua_rt.obj" })
    $NeedRt = -not (Test-Path -LiteralPath $RtObj)
    if (-not $NeedRt) { try { [IO.Directory]::SetLastWriteTime($RtCache, (Get-Date)) } catch { } }   # in use: not to be trimmed
    $RtTmp = Join-Path $Work "rt"
    if ($NeedRt) {
        New-Item -ItemType Directory -Force -Path $RtTmp | Out-Null
        foreach ($csub in @("build\rt", "build\plug")) {
            $cdir = Join-Path $RepoRoot $csub
            if (Test-Path -LiteralPath $cdir) {
                $citems = @(Get-ChildItem -LiteralPath $cdir -Directory -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending)
                if ($citems.Count -gt 32) {
                    # only what nobody used for 10 minutes: another build may be about to link the rest
                    $citems | Select-Object -Skip 16 | Where-Object { $_.LastWriteTime -lt (Get-Date).AddMinutes(-10) } | Remove-Item -Recurse -Force -ErrorAction SilentlyContinue
                }
            }
        }
    }

    $OutAbs = $null
    $Built = Join-Path $Work "$Stem.exe"

    # Native plugins: the compiler wrote "$GenC.plan" (tab-separated: abi 1; cc <key> <src> <genh> <incs;-joined or -> <defs;-joined or ->; lib <os> <name>).
    # Each cc line is compiled once into build\plug\<key>-<hash of compiler id and flags>\ and linked in; `lib windows` lines add system libraries.
    $PlanObjs = @(); $PlanLibs = @(); $PlanCc = @(); $PlanFail = 0
    $PlanFile = "$GenC.plan"
    if (Test-Path -LiteralPath $PlanFile) {
        $psha = [System.Security.Cryptography.SHA256]::Create()
        $FlagHash = ([System.BitConverter]::ToString($psha.ComputeHash([System.Text.Encoding]::UTF8.GetBytes("$CcId $Flags we-proto"))) -replace "-", "").Substring(0, 16)
        foreach ($line in [System.IO.File]::ReadAllLines($PlanFile)) {
            $f = $line.Split("`t")
            if ($f[0] -eq "abi") { if ($f[1] -ne "1") { [Console]::Error.WriteLine("hua: this plugin plan is for C interface version $($f[1]); hua.ps1 reads version 1"); $PlanFail = 1 } }
            elseif ($f[0] -eq "cc") {
                $ext = if ($CcKind -eq "gnu") { ".o" } else { ".obj" }
                $vtag = if ($CcId -like "zig-*" -and $f[4] -match '(^|;|\\|/)vendor($|;|\\|/)') { "-noubsan" } else { "" }
                $dir = Join-Path $RepoRoot ("build\plug\" + $f[1] + "-" + $FlagHash + $vtag)
                $obj = Join-Path $dir ([System.IO.Path]::GetFileNameWithoutExtension($f[2]) + $ext)
                $PlanObjs += $obj
                if (Test-Path -LiteralPath $dir) { try { [IO.Directory]::SetLastWriteTime($dir, (Get-Date)) } catch { } }   # in use: not to be trimmed
                if (-not (Test-Path -LiteralPath $obj)) { $PlanCc += ,@($f[2], $f[3], $f[4], $f[5], $obj, $dir) }
            }
            elseif ($f[0] -eq "lib" -and $f[1] -eq "windows") { $PlanLibs += $f[2] }
        }
        if ($PlanFail) { $code = 1; break }
    }
    $PlanTmp = Join-Path $Work "plug"

    if ($CcKind -eq "gnu") {
        # code a program never calls is left out of it: each function and datum in its own section, then the linker drops the unused ones
        $GnuFlags = @("-std=gnu11", $OptGnu, "-ffp-contract=off", "-ffunction-sections", "-fdata-sections", "-falign-functions=32", "-w", "-I", $RtDir)
        # a program may nest brackets 200 deep, up to 600 in C; an older clang stops at 256 (as in tools/cc.sh)
        if ($CcId -like "override:*" -and (Split-Path -Leaf $CcPath) -match "clang") { $GnuFlags += "-fbracket-depth=2048" }
        $GnuLibs = @("-lshell32", "-luser32", "-lgdi32", "-lwinhttp", "-lws2_32", "-ladvapi32", "-lcomdlg32", "-lole32", "-lshlwapi", "-Wl,--stack,268435456", "-Wl,--gc-sections")
        # zig's Windows linker drops unused code only when it writes no debug symbols; nothing at run time reads them
        if ($CcId -like "zig-*") { $GnuLibs += "-s" }
        # zig accepts -mwindows and ignores it, so it gets the linker option; gcc keeps -mwindows
        if ($IsGuiBuild) { $GnuLibs += $(if ($CcId -like "zig-*") { "-Wl,--subsystem,windows" } else { "-mwindows" }) }
        if ($NeedRt) {
            & $CcPath @CcPre @GnuFlags -c (Join-Path $RtDir "hua_rt.c") -o (Join-Path $RtTmp "hua_rt.o")
            if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE; break }
        }
        $ObjForLink = if ($NeedRt) { Join-Path $RtTmp "hua_rt.o" } else { $RtObj }
        foreach ($pc in $PlanCc) {
            New-Item -ItemType Directory -Force -Path $PlanTmp, $pc[5] | Out-Null
            $a = @($GnuFlags + @("-include", $pc[1]))
            if ($CcId -like "zig-*" -and $pc[2] -match '(^|;|\\|/)vendor($|;|\\|/)') { $a += "-fno-sanitize=undefined" }
            foreach ($d in $pc[2].Split(";")) { if ($d -and $d -ne "-") { $a += @("-I", $d) } }
            foreach ($d in $pc[3].Split(";")) { if ($d -and $d -ne "-") { $a += "-D$d" } }
            $tmpo = Join-Path $PlanTmp ([System.IO.Path]::GetFileName($pc[4]))
            & $CcPath @CcPre @a -c $pc[0] -o $tmpo
            if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE; $PlanFail = 1; break }
            try { Move-Item -LiteralPath $tmpo -Destination $pc[4] -ErrorAction Stop } catch {
                if (Test-Path -LiteralPath $tmpo) { $idxP = [array]::IndexOf($PlanObjs, $pc[4]); if ($idxP -ge 0) { $PlanObjs[$idxP] = $tmpo } }
            }
        }
        if ($PlanFail) { break }
        $PlanLibArgs = @($PlanLibs | ForEach-Object { "-l$_" })
        if (Test-Path -LiteralPath "$GenC.units") {
            $UBase = if ($env:HUA_UNIT_CACHE) { $env:HUA_UNIT_CACHE } else { Join-Path $RepoRoot "build\unit" }
            $UDir = Join-Path $UBase $Key
            New-Item -ItemType Directory -Force -Path $UDir | Out-Null
            $UnitObjs = @()
            $AllUnits = @($GenC) + @([System.IO.File]::ReadAllLines("$GenC.units") | Where-Object { $_ })
            $ui = 0
            foreach ($uf in $AllUnits) {
                $uh = ([BitConverter]::ToString($sha.ComputeHash([IO.File]::ReadAllBytes($uf)))).Replace("-", "").ToLowerInvariant()
                $uo = Join-Path $UDir "$uh.o"
                $UnitObjs += $uo
                if (-not (Test-Path -LiteralPath $uo)) {
                    $utmp = Join-Path $Work "u_$ui.o"
                    & $CcPath @CcPre @GnuFlags -c $uf -o $utmp
                    if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE; $PlanFail = 1; break }
                    try { Move-Item -LiteralPath $utmp -Destination $uo -ErrorAction Stop } catch {
                        if (Test-Path -LiteralPath $utmp) { $UnitObjs[$UnitObjs.Count - 1] = $utmp }
                    }
                }
                $ui++
            }
            if ($PlanFail) { break }
            # one object per module: too many for a command line (32,767 characters) in a big program, so they go in a response file
            $LinkRsp = Join-Path $Work "link.rsp"
            [IO.File]::WriteAllLines($LinkRsp, [string[]]@(@($UnitObjs) + @($ObjForLink) + @($PlanObjs) | Where-Object { $_ } | ForEach-Object { '"' + $_.Replace('\', '/') + '"' }))
            & $CcPath @CcPre @GnuFlags "@$LinkRsp" @GnuLibs @PlanLibArgs -o $Built
            if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE; break }
        } else {
            & $CcPath @CcPre @GnuFlags $GenC $ObjForLink @PlanObjs @GnuLibs @PlanLibArgs -o $Built
            if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE; break }
        }
    }
    else {
        # MSVC environment: an already-open developer shell, else cached vcvars64 env in build\msvc_env.txt, else vswhere/vcvars64.bat
        $ClCmd = Get-Command cl.exe -ErrorAction SilentlyContinue
        if (-not $ClCmd) {
            $EnvCache = Join-Path $RepoRoot "build\msvc_env.txt"
            $LoadedCache = $false
            if (Test-Path -LiteralPath $EnvCache) {
                $clines = [System.IO.File]::ReadAllLines($EnvCache)
                if ($clines.Count -ge 2) {
                    $hdr = $clines[0].Split("|")
                    if ($hdr.Count -eq 2 -and (Test-Path -LiteralPath $hdr[0]) -and ([string]([System.IO.File]::GetLastWriteTimeUtc($hdr[0]).Ticks) -eq $hdr[1])) {
                        for ($ei = 1; $ei -lt $clines.Count; $ei++) {
                            $eq = $clines[$ei].IndexOf("=")
                            if ($eq -gt 0) { [System.Environment]::SetEnvironmentVariable($clines[$ei].Substring(0, $eq), $clines[$ei].Substring($eq + 1), "Process") }
                        }
                        $LoadedCache = $true
                    }
                }
            }
            if (-not $LoadedCache) {
                $vcvars = $null
                $vw = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
                if (Test-Path -LiteralPath $vw) {
                    $vs = & $vw -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1
                    if ($vs) { $vcvars = Join-Path $vs "VC\Auxiliary\Build\vcvars64.bat" }
                }
                if (-not $vcvars -or -not (Test-Path -LiteralPath $vcvars)) { $vcvars = "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" }
                if (-not (Test-Path -LiteralPath $vcvars)) { [Console]::Error.WriteLine("hua: no C compiler found. Run 'hua.cmd toolchain' once to fetch the bundled one (about 100 MB, checked against a pinned SHA-256), or install Visual Studio Build Tools, or set HUA_CC."); $code = 1; break }
                $vcOut = cmd /c "`"$vcvars`" >nul && set PATH && set INCLUDE && set LIB && set LIBPATH"
                if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE; break }
                $saveLines = @("$vcvars|$([System.IO.File]::GetLastWriteTimeUtc($vcvars).Ticks)")
                foreach ($vl in $vcOut) {
                    if ($vl -match "^(PATH|INCLUDE|LIB|LIBPATH)=(.*)$") {
                        [System.Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], "Process")
                        $saveLines += "$($Matches[1])=$($Matches[2])"
                    }
                }
                New-Item -ItemType Directory -Force -Path (Join-Path $RepoRoot "build") | Out-Null
                [System.IO.File]::WriteAllLines($EnvCache, $saveLines, (New-Object System.Text.UTF8Encoding($false)))
            }
            $ClCmd = Get-Command cl.exe -ErrorAction SilentlyContinue
            if (-not $ClCmd) { [Console]::Error.WriteLine("hua: cl.exe not found after vcvars64"); $code = 1; break }
        }
        $ClExe = $ClCmd.Source
        $MsvcBase = @("/nologo", "/W3", $OptMsvc, "/bigobj", "/Gy", "/Gw", "/std:c11")
        $QuietCl = ($Command -eq "run" -or $Command -eq "test" -or $Command -eq "patch")
        if ($NeedRt) {
            if ($QuietCl) {
                $clOut = & $ClExe @MsvcBase /c "/I$RtDir" "$RtDir\hua_rt.c" "/Fo:$RtTmp\hua_rt.obj"
                if ($LASTEXITCODE -ne 0) { $clOut | ForEach-Object { [Console]::Error.WriteLine($_) }; $code = $LASTEXITCODE; break }
                if ($Verbose) { $clOut | ForEach-Object { [Console]::Error.WriteLine($_) } }
            } else {
                & $ClExe @MsvcBase /c "/I$RtDir" "$RtDir\hua_rt.c" "/Fo:$RtTmp\hua_rt.obj"
                if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE; break }
            }
        }
        $ObjForLink = if ($NeedRt) { "$RtTmp\hua_rt.obj" } else { $RtObj }
        foreach ($pc in $PlanCc) {
            New-Item -ItemType Directory -Force -Path $PlanTmp, $pc[5] | Out-Null
            $ca = @($MsvcBase + @("/we4028", "/we4113", "/we4133", "/we4047", "/c", "/I$RtDir", "/FI$($pc[1])"))
            foreach ($d in $pc[2].Split(";")) { if ($d -and $d -ne "-") { $ca += "/I$d" } }
            foreach ($d in $pc[3].Split(";")) { if ($d -and $d -ne "-") { $ca += "/D$d" } }
            $tmpo = Join-Path $PlanTmp ([System.IO.Path]::GetFileName($pc[4]))
            if ($QuietCl) {
                $clOut = & $ClExe @ca $pc[0] "/Fo:$tmpo"
                if ($LASTEXITCODE -ne 0) { $clOut | ForEach-Object { [Console]::Error.WriteLine($_) }; $code = $LASTEXITCODE; $PlanFail = 1; break }
                if ($Verbose) { $clOut | ForEach-Object { [Console]::Error.WriteLine($_) } }
            } else {
                & $ClExe @ca $pc[0] "/Fo:$tmpo"
                if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE; $PlanFail = 1; break }
            }
            try { Move-Item -LiteralPath $tmpo -Destination $pc[4] -ErrorAction Stop } catch {
                if (Test-Path -LiteralPath $tmpo) { $idxP = [array]::IndexOf($PlanObjs, $pc[4]); if ($idxP -ge 0) { $PlanObjs[$idxP] = $tmpo } }
            }
        }
        if ($PlanFail) { break }
        $PlanObjArgs = ""; foreach ($o in $PlanObjs) { $PlanObjArgs += " `"$o`"" }
        foreach ($l in $PlanLibs) { $PlanObjArgs += " $l.lib" }
        New-Item -ItemType Directory -Force -Path $PlanTmp | Out-Null
        $Rsp = Join-Path $PlanTmp "link.rsp"
        if (Test-Path -LiteralPath "$GenC.units") {
            $UBase = if ($env:HUA_UNIT_CACHE) { $env:HUA_UNIT_CACHE } else { Join-Path $RepoRoot "build\unit" }
            $UDir = Join-Path $UBase $Key
            New-Item -ItemType Directory -Force -Path $UDir | Out-Null
            $UnitObjs = @()
            $AllUnits = @($GenC) + @([System.IO.File]::ReadAllLines("$GenC.units") | Where-Object { $_ })
            $ui = 0
            foreach ($uf in $AllUnits) {
                $uh = ([BitConverter]::ToString($sha.ComputeHash([IO.File]::ReadAllBytes($uf)))).Replace("-", "").ToLowerInvariant()
                $uo = Join-Path $UDir "$uh.obj"
                $UnitObjs += $uo
                if (-not (Test-Path -LiteralPath $uo)) {
                    $utmp = Join-Path $Work "u_$ui.obj"
                    if ($QuietCl) {
                        $clOut = & $ClExe @MsvcBase /c "/I$RtDir" $uf "/Fo:$utmp"
                        if ($LASTEXITCODE -ne 0) { $clOut | ForEach-Object { [Console]::Error.WriteLine($_) }; $code = $LASTEXITCODE; $PlanFail = 1; break }
                        if ($Verbose) { $clOut | ForEach-Object { [Console]::Error.WriteLine($_) } }
                    } else {
                        & $ClExe @MsvcBase /c "/I$RtDir" $uf "/Fo:$utmp"
                        if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE; $PlanFail = 1; break }
                    }
                    try { Move-Item -LiteralPath $utmp -Destination $uo -ErrorAction Stop } catch {
                        if (Test-Path -LiteralPath $utmp) { $UnitObjs[$UnitObjs.Count - 1] = $utmp }
                    }
                }
                $ui++
            }
            if ($PlanFail) { break }
            $UnitArgs = ""; foreach ($uo in $UnitObjs) { $UnitArgs += " `"$uo`"" }
            [System.IO.File]::WriteAllText($Rsp, "$UnitArgs `"$ObjForLink`"$PlanObjArgs`r`n", (New-Object System.Text.UTF8Encoding($false)))
            $LinkArgs = @($MsvcBase + @("@$Rsp", "/Fe:$Built", "/link", "/STACK:268435456"))
        } else {
            [System.IO.File]::WriteAllText($Rsp, "`"$GenC`" `"$ObjForLink`"$PlanObjArgs`r`n", (New-Object System.Text.UTF8Encoding($false)))
            $LinkArgs = @($MsvcBase + @("/I$RtDir", "@$Rsp", "/Fe:$Built", "/Fo:$Work\", "/link", "/STACK:268435456"))
        }
        if ($IsGuiBuild) { $LinkArgs += @("/SUBSYSTEM:WINDOWS", "/ENTRY:mainCRTStartup") }
        if ($QuietCl) {
            $clOut = & $ClExe @LinkArgs
            if ($LASTEXITCODE -ne 0) { $clOut | ForEach-Object { [Console]::Error.WriteLine($_) }; $code = $LASTEXITCODE; break }
            if ($Verbose) { $clOut | ForEach-Object { [Console]::Error.WriteLine($_) } }
        } else {
            & $ClExe @LinkArgs
            if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE; break }
        }
    }
    if ($NeedRt) {
        New-Item -ItemType Directory -Force -Path $RtCache | Out-Null
        try { Move-Item -LiteralPath (Join-Path $RtTmp (Split-Path -Leaf $RtObj)) -Destination $RtObj -ErrorAction Stop } catch { }   # another run may have won
    }

    if ($Command -eq "build") {
        if ($OutExe -eq "") { New-Item -ItemType Directory -Force -Path (Join-Path $RepoRoot "build\cli") | Out-Null; $OutAbs = Join-Path $RepoRoot "build\cli\$Stem.exe" }
        elseif ([System.IO.Path]::IsPathRooted($OutExe)) { $OutAbs = $OutExe }
        else { $OutAbs = Join-Path (Get-Location) $OutExe }
        $tmpOut = "$OutAbs.tmp.$PID"
        Copy-Item -LiteralPath $Built -Destination $tmpOut -Force
        try { Move-Item -LiteralPath $tmpOut -Destination $OutAbs -Force -ErrorAction Stop }
        catch {
            Remove-Item -LiteralPath $tmpOut -Force -ErrorAction SilentlyContinue
            [Console]::Error.WriteLine("cannot replace $OutAbs; if that program is running, close it and build again ($($_.Exception.Message.Trim()))")
            $code = 1; break
        }
        Write-Host "Built: $OutAbs"
        $code = 0; break
    }
    $MsCc = $SwCc.ElapsedMilliseconds; $SwRun = [System.Diagnostics.Stopwatch]::StartNew()
    if ($Command -eq "test" -or $Command -eq "patch") {
        $psi = New-Object System.Diagnostics.ProcessStartInfo
        $psi.FileName = $Built
        $psi.UseShellExecute = $false
        $psi.RedirectStandardOutput = $true
        $psi.RedirectStandardError = $true
        $p = [System.Diagnostics.Process]::Start($psi)
        $outTask = $p.StandardOutput.ReadToEndAsync()
        $errTask = $p.StandardError.ReadToEndAsync()
        $p.WaitForExit()
        $so = $outTask.GetAwaiter().GetResult()
        $se = $errTask.GetAwaiter().GetResult()
        if ($Command -eq "patch" -and -not $PatchVerbose -and $p.ExitCode -ne 0) { Write-Host "PATCH REJECTED"; if ($so) { [Console]::Out.Write((Add-HuaPatchCalls $so $EntryAbs $StageHua $StageManifest)) } }
        elseif ($so) { [Console]::Out.Write($so) }
        if ($se) { [Console]::Error.Write($se) }
        $code = $p.ExitCode
        if ($Command -eq "test") { Write-HuaTimings $GenC "cc $MsCc run $($SwRun.ElapsedMilliseconds)" }
        # group 15c: a failing `test` ends with one `hua diagnose` hint line (HUA_TEST_HINT=0: none). UNTESTED-WIN
        if ($Command -eq "test" -and -not $Fuzz -and $code -ne 124 -and $env:HUA_TEST_HINT -ne "0" -and $so -match '(?m)^\d+ examples?: \d+ passed, [1-9]\d* failed\r?$') { Write-Host "hint: run hua diagnose $EntryHua to group failures by rule" }
    } else {
        # Started with -File (hua.cmd, hua.exe), nothing in PowerShell can be reading the output: give the program our own
        # standard output, so its bytes arrive as written. Otherwise read lines, so `$x = .\hua.ps1 run ..` still works.
        $argv = [Environment]::GetCommandLineArgs()
        $at = 0..($argv.Count - 1) | Where-Object { $argv[$_] -eq "-File" } | Select-Object -First 1
        $asFile = $null -ne $at -and $argv.Count -gt $at + 1 -and [System.IO.Path]::GetFullPath($argv[$at + 1]) -eq $PSCommandPath
        Invoke-NativeExact $Built $PassArgs -Inherit:$asFile
        $code = $script:NativeExitCode
    }
    if ($Command -eq "patch" -and $code -eq 0 -and (Test-Path -LiteralPath $StageManifest)) {
        $bakDir = Join-Path $Work "backup"
        New-Item -ItemType Directory -Force -Path $bakDir | Out-Null
        $pairs = @()
        $idx = 0
        foreach ($ml in Get-Content -LiteralPath $StageManifest -Encoding UTF8) {
            if (-not $ml.Trim()) { continue }
            $parts = $ml.Split("`t", 2)
            $bak = Join-Path $bakDir ("f_$idx.bak")
            Copy-Item -LiteralPath $parts[1] -Destination $bak -Force
            $pairs += ,@($parts[0], $parts[1], $bak)
            $idx++
        }
        $committed = @()
        $commitErr = $null
        $curTmp = $null
        try {
            foreach ($p in $pairs) {
                $curTmp = "$($p[1]).hua_$([guid]::NewGuid().ToString('N')).tmp"
                $fs = [System.IO.File]::Open($curTmp, [System.IO.FileMode]::CreateNew, [System.IO.FileAccess]::Write)
                try {
                    $bytes = [System.IO.File]::ReadAllBytes($p[0])
                    $fs.Write($bytes, 0, $bytes.Length)
                } finally { $fs.Dispose() }
                Move-Item -LiteralPath $curTmp -Destination $p[1] -Force
                $curTmp = $null
                $committed += ,$p
            }
        } catch {
            $commitErr = $_.Exception.Message
            if ($curTmp) { Remove-Item -LiteralPath $curTmp -Force -ErrorAction SilentlyContinue }
            foreach ($c in $committed) {
                try { Copy-Item -LiteralPath $c[2] -Destination $c[1] -Force } catch { }
            }
        }
        if ($commitErr) {
            [Console]::Error.WriteLine("patch batch commit failed ($commitErr); rolled back all files")
            $code = 1; break
        }
        Write-Host ($StageInfo -replace "^STAGED:", "OK: patched")
    } elseif ($Command -eq "patch" -and $code -eq 0 -and (Test-Path -LiteralPath $StageHua)) {
        $tmpDst = "$EntryAbs.hua_$([guid]::NewGuid().ToString('N')).tmp"
        try {
            $fs = [System.IO.File]::Open($tmpDst, [System.IO.FileMode]::CreateNew, [System.IO.FileAccess]::Write)
            try {
                $bytes = [System.IO.File]::ReadAllBytes($StageHua)
                $fs.Write($bytes, 0, $bytes.Length)
            } finally { $fs.Dispose() }
            Move-Item -LiteralPath $tmpDst -Destination $EntryAbs -Force
            $tmpDst = $null
        } finally {
            if ($tmpDst) { Remove-Item -LiteralPath $tmpDst -Force -ErrorAction SilentlyContinue }
        }
        Write-Host ($StageInfo -replace "^STAGED:", "OK: patched")
        # B2: the test files that use the patched module (listed by bin\hua in <stage>.users) run against the patched file; one line says how they did. UNTESTED-WIN
        $usersFile = "$StageHua.users"
        if (Test-Path -LiteralPath $usersFile) {
            Remove-Item Env:HUA_TEST_VERBOSE -ErrorAction SilentlyContinue; Remove-Item Env:HUA_FUZZ_SOFT -ErrorAction SilentlyContinue
            $self = $MyInvocation.MyCommand.Path; $udir = Split-Path -Parent $EntryAbs; $un = 0; $ufail = @()
            foreach ($uf in Get-Content -LiteralPath $usersFile -Encoding UTF8) {
                if (-not $uf.Trim()) { continue }
                $un++
                & powershell -NoProfile -ExecutionPolicy Bypass -File $self test $uf *> $null
                if ($LASTEXITCODE -ne 0) {
                    $shown = $uf
                    if ($shown.StartsWith($udir, [System.StringComparison]::OrdinalIgnoreCase)) { $shown = $shown.Substring($udir.Length).TrimStart('\', '/') }
                    $ufail += $shown
                }
            }
            if ($ufail.Count -gt 0) { Write-Host "users: $($ufail.Count) of $un test files FAIL ($($ufail -join ', '))" }
            elseif ($un -eq 1) { Write-Host "users: 1 test file passes" }
            else { Write-Host "users: $un test files pass" }
        }
    } elseif ($Command -eq "patch" -and $code -ne 0) {
        if ($IsPatchBatch) {
            [Console]::Error.WriteLine("patch tests/fuzz failed; no files changed")
        } else {
            [Console]::Error.WriteLine("patch tests/fuzz failed; $EntryHua untouched")
        }
    }
  } while ($false)
}
finally {
    Remove-Item -LiteralPath $Work -Recurse -Force -ErrorAction SilentlyContinue
}
exit $code
