# One answer before a push: tests the committed HEAD on Windows, Linux (WSL) and a Mac over SSH, all at the same time.
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\prepush.ps1                        full run
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\prepush.ps1 -Tests generics,events quick run while coding
# Each system builds from a clean copy of the commit; nothing built in this folder is copied in, and uncommitted files are
# not tested. Every part runs as a GitHub runner would run it, next to the others:
#   Windows  the steps of .github\workflows\ci-windows.yml, read from that file: each job in a fresh clone that holds only the
#            checkout and the two programs of the build job, its steps started from PowerShell 7 (or cmd) after vcvars64, no HUA_CC,
#            the bundled compiler hidden, 4 processors, and TEMP given as a short 8.3 path (GitHub's is C:\Users\RUNNER~1\...).
#            The path-sensitive suites run a second time with a long TEMP path, and a few extra checks follow (see $extra).
#   Linux    tools/gate in its three parts and tools/proof/sanitize.sh, each on 4 processors of WSL.
#   Mac      tools/gate, and the suites once more at background priority, where this Mac is slower than GitHub's, the timed ones also under load (-SkipMacSlow: not).
#            With GitHub's PATH order, and without `timeout`, which their Macs do not have.
# A suite that leaves a part out because something is missing here fails, when GitHub's runners test that part (tools/skips.txt).
# The Mac is named by -Mac or the environment variable HUA_PREPUSH_MAC (user@host); HUA_PREPUSH_MAC_KEYALIAS, if set, is
# passed to ssh as HostKeyAlias. -MacDir is the folder used there. -Tag names this run's folders, so that two runs do not meet.
# A system that cannot be tested is a FAIL unless it is left out with -SkipWindows, -SkipLinux or -SkipMac (the result is then
# PARTIAL PASS).
# -FullSanitize also runs every pass fixture with a sanitized runtime, and the whole manifest with a sanitized compiler, in a
# further Linux copy. It needs a few GB of memory and adds to the load.
# The speed budgets are not timed when the systems run side by side (the load would fail them); -Serial times them.
# -ListWindows prints the steps found in ci-windows.yml and stops (HUA_PREPUSH_WORKFLOW names another file; for the test).
# Logs: build\prepush\ (the step lines and the result line also in summary.log). Exit 0 pass or partial pass, 1 fail, 2 not started.
param(
    [string]$Mac = $env:HUA_PREPUSH_MAC,
    [string]$MacKeyAlias = $env:HUA_PREPUSH_MAC_KEYALIAS,
    [string]$MacDir = "hooah-test", [ValidatePattern('^[A-Za-z0-9_-]*$')][string]$Tag = "",
    [int]$LinuxJ = 4, [int]$MacJ = 4,
    [switch]$Serial, [switch]$FullSanitize, [switch]$SkipWindows, [switch]$SkipLinux, [switch]$SkipMac, [switch]$SkipMacSlow,
    [switch]$ListWindows, [string]$WinJob = "",   # -WinJob: used by this script for one Windows job
    [string[]]$Tests = @()
)
$ErrorActionPreference = "Continue"
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location -LiteralPath $root

# One Windows job (this script starts itself once per job): its steps, in its folder, on its 4 processors. One result line a step.
if ($WinJob) {
    $spec = Get-Content -Raw -LiteralPath $WinJob | ConvertFrom-Json
    [Diagnostics.Process]::GetCurrentProcess().ProcessorAffinity = [IntPtr][long]$spec.Mask   # the programs it starts inherit it
    # a new session's environment, not that of the window or the git hook this was started from
    Get-ChildItem env: | Where-Object { $_.Name -match '^(HUA_|GIT_|MSYS|MINGW)' -or $_.Name -in "CI", "INCLUDE", "LIB", "LIBPATH", "CL", "VSINSTALLDIR", "VSCMD_VER", "NoDefaultCurrentDirectoryInExePath" } | ForEach-Object { Remove-Item -LiteralPath "env:$($_.Name)" }
    $env:PATH = [Environment]::GetEnvironmentVariable("Path", "Machine") + ";" + [Environment]::GetEnvironmentVariable("Path", "User")
    $env:PSModulePath = [Environment]::GetEnvironmentVariable("PSModulePath", "Machine")
    $env:TEMP = $spec.Temp; $env:TMP = $spec.Temp
    $env:CI = "true"; $env:GITHUB_ACTIONS = "true"; $env:NUMBER_OF_PROCESSORS = "4"
    $env:HUA_STRICT_SKIPS = "1"
    $hide = Join-Path $spec.Dir "build\no-toolchain"   # GitHub's runner has no bundled zig
    Set-Location -LiteralPath $spec.Dir
    $n = 0
    foreach ($s in $spec.Steps) {
        $n++
        if ($s.Uses) {
            if ($s.Uses -like "ilammy/msvc-dev-cmd@*") {
                & cmd /d /c "call `"$($spec.Vcvars)`" >nul && set" | ForEach-Object { if ($_ -match '^([^=]+)=(.*)$') { Set-Item -LiteralPath "env:$($Matches[1])" -Value $Matches[2] } }
            }
            continue   # the clone and the two programs are already here
        }
        $file = "$($spec.Out)-$n"; $log = "$file.log"
        if ($s.Zig) { Remove-Item env:HUA_TOOLCHAIN_DIR -ErrorAction SilentlyContinue } else { $env:HUA_TOOLCHAIN_DIR = $hide }
        $set = @{}
        foreach ($v in @($s.Env)) { if ($v) { $k, $val = $v -split '=', 2; $set[$k] = [Environment]::GetEnvironmentVariable($k); Set-Item -LiteralPath "env:$k" -Value $val } }
        $sw = [Diagnostics.Stopwatch]::StartNew()
        if ($s.Shell -eq "cmd") {   # both shells are started the way GitHub's runner starts them
            [System.IO.File]::WriteAllText("$file.cmd", "@echo off`r`n" + (($s.Run -split "`n") -join "`r`n") + "`r`n")
            $start = "@call `"$file.cmd`" > `"$log`" 2>&1"
        }
        else {
            [System.IO.File]::WriteAllText("$file.ps1", "`$ErrorActionPreference = 'stop'`r`n" + (($s.Run -split "`n") -join "`r`n") + "`r`nif ((Test-Path -LiteralPath variable:\LASTEXITCODE)) { exit `$LASTEXITCODE }`r`n")
            $start = "@pwsh -NoProfile -NonInteractive -Command `". '$file.ps1'`" > `"$log`" 2>&1"
        }
        [System.IO.File]::WriteAllText("$file-start.cmd", "$start`r`n")
        & cmd /d /c "$file-start.cmd"
        $rc = $LASTEXITCODE
        foreach ($k in $set.Keys) { [Environment]::SetEnvironmentVariable($k, $set[$k]) }
        Add-Content -LiteralPath "$($spec.Out).result" -Value ("{0}`t{1}`t{2}`t{3}" -f $rc, [int]$sw.Elapsed.TotalSeconds, $n, $s.Name)
        if ($rc -ne 0 -and $spec.Job -eq "build") { break }
    }
    exit 0
}

# The steps of ci-windows.yml, job by job. Only the forms that file uses are understood; anything else is an error, never ignored.
function Read-WindowsWorkflow($path) {
    $jobs = [ordered]@{}; $job = $null; $step = $null; $block = ""; $errors = @(); $in = $false
    foreach ($line in [System.IO.File]::ReadAllLines($path)) {
        $ind = $line.Length - $line.TrimStart().Length; $text = $line.Trim()
        if ($block -eq "run") { if (-not $text -or $ind -ge 10) { $step.Run += $(if ($line.Length -gt 10) { $line.Substring(10) } else { "" }) + "`n"; continue } else { $block = "" } }
        if (-not $text -or $text.StartsWith("#")) { continue }
        if ($block -eq "env" -and $ind -ge 10) { if ($text -match '^([A-Za-z0-9_]+): *("([^"]*)"|[^#"]*?) *(#.*)?$') { $step.Env += "$($Matches[1])=$(if ($null -ne $Matches[3]) { $Matches[3] } else { $Matches[2] })" } else { $errors += $text }; continue }
        if ($block -eq "with" -and $ind -ge 10) { continue }
        $block = ""
        if (-not $in) { if ($text -eq "jobs:") { $in = $true } elseif ($text -notmatch '^(name: .*|on:|push:|pull_request:)$') { $errors += $text }; continue }
        if ($ind -eq 2 -and $text -match '^([a-z_]+):$') { $job = $Matches[1]; $jobs[$job] = New-Object System.Collections.ArrayList; $step = $null; continue }
        if ($ind -eq 4) { if ($text -notmatch '^(needs: build|runs-on: windows-latest|timeout-minutes: \d+|steps:)$') { $errors += $text }; continue }
        if ($ind -eq 6 -and $text.StartsWith("- ")) { $step = [pscustomobject]@{ Name = ""; Uses = ""; Shell = ""; Env = @(); Run = ""; Zig = $false }; [void]$jobs[$job].Add($step); $text = $text.Substring(2); $ind = 8 }
        if ($ind -ne 8 -or -not $step) { $errors += $text; continue }
        if ($text -match '^name: (.+)$') { $step.Name = $Matches[1] }
        elseif ($text -match '^uses: (actions/(checkout|upload-artifact|download-artifact)@v\d+|ilammy/msvc-dev-cmd@v\d+)( +#.*)?$') { $step.Uses = $Matches[1] }
        elseif ($text -match '^shell: (cmd|pwsh)$') { $step.Shell = $Matches[1] }
        elseif ($text -match '^(env|with):$') { $block = $Matches[1] }
        elseif ($text -eq 'run: |') { $block = "run" }
        elseif ($text -match '^run: ([^|>].*)$') { $step.Run = $Matches[1] }
        else { $errors += $text }
    }
    foreach ($j in $jobs.Keys) { foreach ($s in $jobs[$j]) { if (-not $s.Uses -and (-not $s.Run -or -not $s.Shell)) { $errors += "$j, step ``$($s.Name)``: no command or no shell" } } }
    if (-not $jobs.Count -or @($jobs.Keys)[0] -ne "build") { $errors += "the first job is not ``build``" }
    @{ Jobs = $jobs; Errors = $errors }
}
if ($ListWindows) {
    $w = Read-WindowsWorkflow $(if ($env:HUA_PREPUSH_WORKFLOW) { $env:HUA_PREPUSH_WORKFLOW } else { Join-Path $root ".github\workflows\ci-windows.yml" })
    foreach ($j in $w.Jobs.Keys) { foreach ($s in $w.Jobs[$j]) { if ($s.Uses) { Write-Output "${j}: uses $($s.Uses)" } else { Write-Output "${j}: $($s.Shell): $((@($s.Env) + @($s.Run.Trim() -replace "`n", '; ')) -join ' ')" } } }
    foreach ($e in $w.Errors) { Write-Output "NOT UNDERSTOOD in ci-windows.yml: $e" }
    exit ([int]($w.Errors.Count -gt 0))
}

# Quick mode: only the named Windows suites, in this folder as it is now.
$Tests = @($Tests | ForEach-Object { $_ -split "," } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
if ($Tests.Count -gt 0) {
    $missing = @($Tests | Where-Object { -not (Test-Path -LiteralPath "compiler\tests\$_\run.ps1") })
    if ($missing.Count -gt 0) { Write-Output "PREPUSH: not started: no suite $($missing -join ', ')"; exit 2 }
    $bad = @()
    foreach ($t in $Tests) {
        $sw = [Diagnostics.Stopwatch]::StartNew()
        & powershell -NoProfile -ExecutionPolicy Bypass -File "compiler\tests\$t\run.ps1"
        if ($LASTEXITCODE -ne 0) { $bad += $t }
        Write-Output ("-- {0}: exit {1} in {2}s" -f $t, $LASTEXITCODE, [int]$sw.Elapsed.TotalSeconds)
    }
    if ($bad.Count) { Write-Output "PREPUSH: FAIL (quick run: $($bad -join ', '))"; exit 1 }
    Write-Output "PREPUSH: PARTIAL PASS (quick run of $($Tests.Count) suite(s), Windows only, working folder)"; exit 0
}

$head = (& git rev-parse --short HEAD 2>$null); if ($LASTEXITCODE -ne 0) { Write-Output "PREPUSH: not started (not a git checkout)"; exit 2 }
$full = (& git rev-parse HEAD)   # the commit under test, also if HEAD moves during the run
$dirty = @(& git status --porcelain 2>$null | Where-Object { $_ })
$logs = Join-Path $root "build\prepush"; New-Item -ItemType Directory -Force -Path $logs | Out-Null
$bundle = Join-Path $logs "head.bundle"
$summary = Join-Path $logs "summary.log"; Set-Content -LiteralPath $summary -Value "commit $full"
& git bundle create $bundle HEAD 2>$null
if ($LASTEXITCODE -ne 0) { Write-Output "PREPUSH: not started (git bundle failed)"; exit 2 }
& git show "${full}:.github/workflows/ci-windows.yml" | Set-Content -Encoding UTF8 -LiteralPath (Join-Path $logs "ci-windows.yml")   # as committed
Write-Output "PREPUSH: testing commit $head$(if ($dirty.Count) { "; $($dirty.Count) uncommitted or untracked file(s) are NOT tested" })"

$total = [Diagnostics.Stopwatch]::StartNew()
$results = @()   # each: name, ok, seconds
$skips = @()
function Add-Result($name, $ok, $secs, $note) {
    $script:results += , @($name, $ok, $secs)
    $text = "{0,-40} {1,-7} {2,5}s  {3}" -f $name, $(if ($ok) { "ok" } else { "FAILED" }), $secs, $note
    Add-Content -LiteralPath $summary -Value $text
    Write-Output $text
}
# rd, not Remove-Item: PowerShell 5.1 stops at a reparse point of an unknown kind (a test makes one) and leaves the whole copy.
function Remove-Copy($path) {
    if (Test-Path -LiteralPath $path) { & cmd /d /c rd /s /q "$path" 2>$null }
    -not (Test-Path -LiteralPath $path)
}
function Write-Script($path, $lines) { [System.IO.File]::WriteAllText($path, (($lines -join "`n") + "`n")) }

# The start of every POSIX script: a fresh clone of the bundle, set up as GitHub's runners are.
function Get-PosixStart($bundlePath, $dir) {
    "rm -rf $dir && git -c advice.detachedHead=false clone -q $bundlePath $dir && cd $dir || { echo 'could not clone'; exit 1; }"
    if (-not $Serial) { "export CI=1" }   # tools/budget.hua then does not time
    "export GITHUB_ACTIONS=true"   # the runners print error annotations under it, and tests must cope with that
    "export HUA_STRICT_SKIPS=1"   # leaving out what GitHub tests is a failure
    # GitHub's runners have no bundled zig, so they build with the installed cc (gcc, Apple clang): hide ours the same way.
    'export HUA_TOOLCHAIN_DIR="$PWD/build/no-toolchain"'
}
# What the tests find on this system, next to what GitHub's runner has.
$showTools = @('echo "tools: $(openssl version 2>&1 | cut -d" " -f1,2), $(python3 --version 2>&1), cc $(cc --version 2>&1 | head -n 1), $(getconf _NPROCESSORS_ONLN) processors"', 'echo "tools: PATH=$SHOWPATH"')
# The gate, or one of its parts, and what it skipped.
function Get-PosixGate($jobs, $part) {
    'HUA_TOOLS=tools; . tools/cc.sh; hua_cc_select && echo "C compiler: $HUA_CC_ID"'
    "sh tools/gate -j $jobs --part $part"; 'gate=$?'
    "grep -hE '^(SKIP|skip )|: SKIP' build/gate.log | sort -u | sed 's/^/skipped: /'"
}
function ConvertTo-WslPath($p) { "/mnt/" + $p.Substring(0, 1).ToLower() + ($p.Substring(2) -replace "\\", "/") }
function Start-Logged($exe, $arguments, $name) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $p = Start-Process -FilePath $exe -ArgumentList $arguments -NoNewWindow -PassThru -RedirectStandardOutput (Join-Path $logs "$name.log") -RedirectStandardError (Join-Path $logs "$name.err")
    $null = $p.Handle   # without this, the times of a process that has ended cannot be read
    @{ Process = $p; Watch = $sw; Name = $name }
}
# $slot: which 4 processors the script gets (GitHub's Linux runner has 4); -1: all of them
function Start-LinuxScript($name, $lines, $slot) {
    $sh = Join-Path $logs "$name.sh"
    if ($slot -ge 0) { $lines = @('if [ -z "$PINNED" ] && [ "$(nproc)" -gt 4 ]; then a=$(( ' + "$slot" + ' * 4 % ($(nproc) / 4 * 4) )); PINNED=1 exec taskset -c "$a-$((a + 3))" bash "$0"; fi; unset PINNED') + $lines }
    Write-Script $sh $lines
    # Under WSLg /tmp/.X11-unix is read-only and the window tests would skip: give this run its own, in a private mount namespace.
    & wsl.exe -- bash -c 'test ! -d /tmp/.X11-unix || test -w /tmp/.X11-unix'
    if ($LASTEXITCODE -eq 0) { return Start-Logged "wsl.exe" @("--", "bash", "`"$(ConvertTo-WslPath $sh)`"") $name }
    $user = "$(& wsl.exe -- id -un)".Trim()
    $wrap = Join-Path $logs "$name-x11.sh"
    Write-Script $wrap @('mount -t tmpfs -o mode=1777 tmpfs /tmp/.X11-unix && exec su - "$1" -c "bash ''$2''"')
    Start-Logged "wsl.exe" @("-u", "root", "--", "unshare", "-m", "--", "sh", "`"$(ConvertTo-WslPath $wrap)`"", $user, "`"$(ConvertTo-WslPath $sh)`"") $name
}
# One part of the gate. All but the suites get their own TMPDIR, because some tests use a fixed name in it.
# WSL puts the Windows folders on PATH; GitHub's runner has none.
$linuxPath = 'PATH=$(echo "$PATH" | tr ":" "\n" | grep -v "^/mnt/" | paste -sd: -); export PATH; SHOWPATH=$PATH'
function Start-Linux($part, $slot) {
    $lines = @($linuxPath) + @(Get-PosixStart "'$(ConvertTo-WslPath $bundle)'" "`"`$HOME/hooah-prepush$Tag-$part`"")
    if ($part -ne "suites") { $lines += 'TMPDIR=$(mktemp -d /tmp/hua-prepush.XXXXXX) || exit 1; export TMPDIR; trap ''rm -rf "$TMPDIR"'' EXIT' } else { $lines += $showTools }
    $lines += Get-PosixGate $LinuxJ $part
    # the program size limits are for the bundled zig, so they are checked with it in a step of their own
    if ($part -eq "checks") { $lines += 'env -u HUA_TOOLCHAIN_DIR sh hua.sh run tools/budget.hua -- --no-timing || gate=1' }
    $lines += 'echo "gate exit: $gate"'
    Start-LinuxScript "linux-$part" $lines $slot
}
function Start-LinuxSanitize {
    $lines = @($linuxPath) + @(Get-PosixStart "'$(ConvertTo-WslPath $bundle)'" "`"`$HOME/hooah-prepush$Tag-san`"")
    $lines += @('TMPDIR=$(mktemp -d /tmp/hua-prepush-san.XXXXXX) || exit 1; export TMPDIR; trap ''rm -rf "$TMPDIR"'' EXIT',
        'sh ./bootstrap.sh >build.log 2>&1 || { echo "sanitize: FAIL bootstrap"; tail -n 5 build.log; exit 1; }',
        "sh tools/proof/sanitize.sh 12", 'echo "sanitize exit: $?"')
    Start-LinuxScript "linux-sanitize" $lines 3
}
function Wait-LinuxSanitize($job) {
    $job.Process.WaitForExit()
    $out = @(Get-Content -LiteralPath (Join-Path $logs "$($job.Name).log") -ErrorAction SilentlyContinue | ForEach-Object { $_ -replace "`0", "" })
    $line = "$($out | Where-Object { $_ -match '^sanitize: (PASS|FAIL)' } | Select-Object -Last 1)"
    $ok = ($out -contains "sanitize exit: 0") -and $line -match '^sanitize: PASS'
    $secs = 0; try { $secs = [int]($job.Process.ExitTime - $job.Process.StartTime).TotalSeconds } catch { }
    Add-Result "Linux sanitizers" $ok $secs $(if ($line) { $line } else { "no result; see build\prepush\$($job.Name).log and .err" })
}
function Start-FullSanitize {
    $sh = Join-Path $logs "sanitize.sh"
    Write-Script $sh @(
        "rm -rf `"`$HOME/hooah-sanitize$Tag`" && git clone -q '$(ConvertTo-WslPath $bundle)' `"`$HOME/hooah-sanitize$Tag`" && cd `"`$HOME/hooah-sanitize$Tag`" || { echo 'could not clone'; exit 1; }",
        'export HUA_TOOLCHAIN_DIR="$PWD/build/no-toolchain" HUA_TEST_TIMEOUT=600',
        'sh ./bootstrap.sh >build.log 2>&1 || { echo "bootstrap FAILED"; tail -n 5 build.log; exit 1; }',
        'SAN_J=8 sh tools/proof/sanitize.sh all', 'echo "runtime exit: $?"',
        'sh tools/proof/san_compiler.sh -j 8', 'echo "compiler exit: $?"')
    Start-Logged "wsl.exe" @("--", "bash", "`"$(ConvertTo-WslPath $sh)`"") "sanitize"
}
function Wait-FullSanitize($job) {
    $job.Process.WaitForExit()
    $out = @(Get-Content -LiteralPath (Join-Path $logs "sanitize.log") -ErrorAction SilentlyContinue | ForEach-Object { $_ -replace "`0", "" })
    $secs = 0; try { $secs = [int]($job.Process.ExitTime - $job.Process.StartTime).TotalSeconds } catch { }
    foreach ($part in @(@("runtime", "sanitize", "every pass fixture"), @("compiler", "san_compiler", "the compiler"))) {
        $line = "$($out | Where-Object { $_ -match "^$($part[1]): (PASS|FAIL)" } | Select-Object -Last 1)"
        Add-Result "sanitizers: $($part[2])" (($out -contains "$($part[0]) exit: 0") -and $line -match ': PASS') $secs $(if ($line) { $line } else { "no result; see build\prepush\sanitize.log and .err" })
    }
}
# The Mac. ssh brings no language setting; GitHub's Mac has one, and there the shell counts characters, not bytes. Its PATH starts
# with Homebrew's folder (so openssl is OpenSSL, not Apple's LibreSSL), and it has no `timeout`: every other program is linked into
# one folder, and that is the PATH.
$macEnv = @('export LANG=en_US.UTF-8', 'SHOWPATH=/opt/homebrew/bin:/opt/homebrew/sbin:/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin',
    'B="$PWD/build/path"; mkdir -p "$B"',
    'for d in $(echo "$SHOWPATH" | tr ":" " "); do for p in "$d"/*; do n=${p##*/}; case $n in timeout|gtimeout) continue ;; esac; [ -x "$p" ] && [ ! -e "$B/$n" ] && ln -s "$p" "$B/$n"; done; done',
    'export PATH="$B"; SHOWPATH="$SHOWPATH (without timeout)"',
    'command -v timeout >/dev/null 2>&1 && { echo "timeout is still on PATH"; exit 1; }')
function Start-MacScript($name, $lines) {
    $sh = Join-Path $logs "$name.sh"
    Write-Script $sh $lines
    $opts = "-o BatchMode=yes -o ServerAliveInterval=30" + $(if ($MacKeyAlias) { " -o HostKeyAlias=$MacKeyAlias" })
    $cmd = Join-Path $logs "$name.cmd"
    [System.IO.File]::WriteAllLines($cmd, [string[]]@(
            "@echo off",
            "ssh $opts $Mac `"mkdir -p $MacDir`" || exit /b 1",
            "scp -q $opts `"$bundle`" ${Mac}:$MacDir/$name$Tag.bundle || exit /b 1",
            "scp -q $opts `"$sh`" ${Mac}:$MacDir/$name$Tag.sh || exit /b 1",
            "ssh $opts $Mac `"sh $MacDir/$name$Tag.sh`""))
    Start-Logged "cmd.exe" @("/d", "/c", "`"$cmd`"") $name
}
function Start-Mac {
    Start-MacScript "mac" (@(Get-PosixStart "`$HOME/$MacDir/mac$Tag.bundle" "`$HOME/$MacDir/prepush$Tag") + $macEnv + $showTools + @(Get-PosixGate $MacJ "all") + 'echo "gate exit: $gate"')
}
# GitHub's Macs have 3 processors that other jobs may share, and tests that wait or time something fail there first. So the suites
# also run with `taskpolicy -b`: macOS then gives them its slow processors and slow disk access (4 to 7 times slower), and the gate
# beside them keeps the fast ones. In a copy and a TMPDIR of its own. Slowing alone did not show the timing failures GitHub's Macs
# had; busy loops (also at background priority) did: the versions of these suites that failed there fail here with this many loops.
$macLoad = "12:events 12:perf 24:impact_project"
function Start-MacSlow {
    Start-MacScript "mac-slow" (@(Get-PosixStart "`$HOME/$MacDir/mac-slow$Tag.bundle" "`$HOME/$MacDir/prepush-slow$Tag") + $macEnv + @(
            'TMPDIR=$(mktemp -d "${TMPDIR:-/tmp}/hua-slow.XXXXXX") || exit 1; export TMPDIR; trap ''rm -rf "$TMPDIR"'' EXIT',
            'sh ./bootstrap.sh >build.log 2>&1 || { echo "SUITES: FAIL (bootstrap)"; tail -n 5 build.log; exit 1; }',
            "taskpolicy -b sh tools/run_suites.sh -j $MacJ main", 'echo "suites exit: $?"',
            'L=""; trap ''kill $L 2>/dev/null; rm -rf "$TMPDIR"'' EXIT; loaded=0',
            "for x in $macLoad; do",
            '  n=${x%%:*}; s=${x#*:}; grep -E "^main +[^ ]+ +$s " tools/suites.txt >build/loaded.txt || { echo "loaded: no suite $s"; loaded=1; }',
            '  while [ $n -gt 0 ]; do taskpolicy -b perl -e "alarm 900; 1 while 1" & L="$L $!"; n=$((n-1)); done',
            '  HUA_SUITES_FILE=build/loaded.txt taskpolicy -b sh tools/run_suites.sh main >build/loaded.log 2>&1 || loaded=1',
            '  sed "s/^SUITES: /loaded, ${x%%:*} loops: /" build/loaded.log; kill $L; wait 2>/dev/null; L=""',
            'done', 'echo "loaded exit: $loaded"'))
}
function Get-LogLines($name) { @(Get-Content -LiteralPath (Join-Path $logs "$name.log") -ErrorAction SilentlyContinue | ForEach-Object { $_ -replace "`0", "" }) }
function Get-Seconds($job) { try { [int]($job.Process.ExitTime - $job.Process.StartTime).TotalSeconds } catch { 0 } }   # a time never costs a result
function Wait-MacSlow($job) {
    $job.Process.WaitForExit()
    $out = Get-LogLines $job.Name
    $line = "$($out | Where-Object { $_ -match '^SUITES: ' } | Select-Object -Last 1)"
    $out | Where-Object { $_ -cmatch 'FAILED' } | ForEach-Object { Write-Output "    mac-slow: $_" }
    $out | Where-Object { $_ -match '^loaded, ' } | ForEach-Object { Write-Output "    mac-slow: $_" }
    Add-Result "Mac suites, slowed" (($out -contains "suites exit: 0") -and ($out -contains "loaded exit: 0") -and $line -match '^SUITES: PASS') (Get-Seconds $job) $(if ($line) { $line } else { "no result; see build\prepush\mac-slow.log and .err" })
}
function Wait-Posix($job, $title) {
    $job.Process.WaitForExit()
    $out = Get-LogLines $job.Name
    $gate = "$($out | Where-Object { $_ -match '^GATE: ' } | Select-Object -Last 1)"
    $ok = ($out -contains "gate exit: 0") -and ($gate -match '^GATE: PASS')
    $out | Where-Object { $_ -match '^tools: ' } | ForEach-Object { Write-Output "    $($job.Name): $_" }
    # Homebrew's python3, as on GitHub's Mac, is newer; say so instead of passing it over
    if ($job.Name -eq "mac" -and ($out -match '^tools: .*Python 3\.([0-9]|1[0-2])\.')) { Write-Output "    mac: note: python3 is Apple's old one; GitHub's Mac has Homebrew's current Python"; $script:notRun += "Mac python3 older than GitHub's" }
    if ($job.Name -eq "mac" -and ($out -match '^tools: LibreSSL')) { $ok = $false; Write-Output "    mac: openssl is LibreSSL; GitHub's Mac has Homebrew's OpenSSL (brew install openssl@3)" }
    $out | Where-Object { $_ -match 'FAILED|^over:|NOT CHECKED' } | ForEach-Object { Write-Output "    $($job.Name): $_" }
    $script:skips += @($out | Where-Object { $_ -match '^skipped: ' } | ForEach-Object { "$($job.Name): $($_.Substring(9))" })
    Add-Result $title $ok (Get-Seconds $job) $(if ($gate) { $gate } else { "no result; see build\prepush\$($job.Name).log and .err" })
}

$linux = @(); $linuxSan = $null; $macJob = $null; $macSlow = $null; $sanJob = $null
$notRun = @()
if ($SkipLinux) { $notRun += "Linux NOT run" }
elseif (-not (Get-Command wsl.exe -ErrorAction SilentlyContinue)) { Add-Result "Linux gate" $false 0 "no wsl.exe (-SkipLinux leaves it out)" }
if ($SkipMac) { $notRun += "Mac NOT run" }
elseif (-not $Mac) { Add-Result "Mac gate" $false 0 "no Mac named: set HUA_PREPUSH_MAC (-SkipMac leaves it out)" }
$doLinux = -not $SkipLinux -and [bool](Get-Command wsl.exe -ErrorAction SilentlyContinue)
$doMac = -not $SkipMac -and [bool]$Mac
$doMacSlow = $doMac -and -not $SkipMacSlow
if ($doMac -and $SkipMacSlow) { $notRun += "slowed Mac suites NOT run" }
if (-not $Serial) {
    if ($doLinux) { $linux = @(Start-Linux "checks" 0; Start-Linux "suites" 1; Start-Linux "manifest" 2); $linuxSan = Start-LinuxSanitize }
    if ($doMac) { $macJob = Start-Mac }
    if ($doMacSlow) { $macSlow = Start-MacSlow }
    if ($FullSanitize -and $doLinux) { $sanJob = Start-FullSanitize }
}

# Windows: the jobs of ci-windows.yml, each in its own clone; the test jobs start when the build job has passed.
# These suites make, name or compare paths. GitHub's TEMP is a short 8.3 path, so all suites run with one; these also with a long one.
$pathSuites = "additions,bootstrap_win,cache_keep,child_procs,cold2,folder_test,frontflags,fs_confined,fs_copy_win,fs_err_win,fs_unzip_win,junction_win,launcher_win,link_long_win,m3_pinning_win,m4_tools_win,mcp_confine,mcp_parity,modroot,native_plugin_win,open_default,patch_compact,patch_strict,proc_env_win,proc_rw_win,reparse_win,review_fixes,run_bytes_win,silent20,silent22,split_units,win_names"
# What the workflow does not run: job, name, command, whether the bundled compiler is visible.
$extra = @(
    @("checks", "the tests of this script and of ci_status.ps1", 'powershell -NoProfile -ExecutionPolicy Bypass -File tools/test_prepush.ps1; if ($LASTEXITCODE) { exit 1 }; powershell -NoProfile -ExecutionPolicy Bypass -File tools/test_ci_status.ps1', $false),
    @("checks", "rebuild.cmd, seed current", './compiler/rebuild.cmd -Install | Tee-Object build/rebuild.log; if ($LASTEXITCODE) { exit 1 }; $t = Get-Content -Raw build/rebuild.log; if ($t -notmatch "self-hosting verified") { throw "no self-hosting verified line" }; if ($t -match "differs from gen2") { throw "the committed seed is stale" }', $false),
    @("paths", "path-sensitive suites, long TEMP", "./tools/run_winsuites.ps1 -j 4 -Only `"$pathSuites`"", $false),
    @("paths", "rtcache with the bundled compiler as its gcc", "./tools/run_winsuites.ps1 -Only rtcache", $true)
)
$win = Join-Path $env:TEMP "hua-prepush-win$Tag"
$vcvars = ""; $temps = @()
function Start-WinJob($job, $steps, $slot) {
    $dir = Join-Path $win $job
    & git -c advice.detachedHead=false clone -q $bundle $dir 2>$null
    if ($LASTEXITCODE -ne 0) { Add-Result "Windows ${job}: clean copy" $false 0 "git clone failed"; return }
    if ($job -ne "build") {   # the artifact of the build job
        New-Item -ItemType Directory -Force -Path (Join-Path $dir "bin") | Out-Null
        Copy-Item -LiteralPath (Join-Path $win "build\bin\hua.exe") -Destination (Join-Path $dir "bin\hua.exe")
        Copy-Item -LiteralPath (Join-Path $win "build\hua.exe") -Destination (Join-Path $dir "hua.exe")
    }
    # not inside the clone's folder: the path may be no longer than on GitHub, or cl.exe meets the 260 character limit
    $tmp = Join-Path $env:USERPROFILE "hua-tmp-$job$Tag"; $script:temps += $tmp; [void](Remove-Copy $tmp); New-Item -ItemType Directory -Force -Path $tmp | Out-Null
    if ($job -ne "paths") {
        $tmp = (New-Object -ComObject Scripting.FileSystemObject).GetFolder($tmp).ShortPath
        if ((Split-Path -Leaf $tmp) -notmatch '~') { Add-Result "Windows ${job}: short TEMP path" $false 0 "this drive makes no 8.3 names, and GitHub's TEMP is one"; return }
    }
    $cpus = [Environment]::ProcessorCount; $mask = [long]0
    for ($i = 0; $i -lt 4; $i++) { $mask = $mask -bor ([long]1 -shl (($slot * 4 + $i) % $cpus)) }
    $out = Join-Path $logs "win-$job"; Remove-Item -Path "$out*" -Force -ErrorAction SilentlyContinue
    $spec = "$out.json"
    [System.IO.File]::WriteAllText($spec, (ConvertTo-Json -Depth 5 @{ Job = $job; Dir = $dir; Temp = $tmp; Mask = $mask; Out = $out; Vcvars = $vcvars; Steps = @($steps) }))
    $j = Start-Logged "powershell.exe" @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", "`"$root\tools\prepush.ps1`"", "-WinJob", "`"$spec`"") "win-$job"
    $j.Job = $job; $j.Out = $out; $j.Want = @($steps | Where-Object { -not $_.Uses }); $j
}
# Gives $true when every step ran and passed.
function Wait-WinJob($j) {
    if (-not $j.Job) { $j; return }   # not started: its FAILED line
    $j.Process.WaitForExit()
    $got = @(Get-Content -LiteralPath "$($j.Out).result" -ErrorAction SilentlyContinue | ForEach-Object { , ($_ -split "`t", 4) })
    for ($i = 0; $i -lt $j.Want.Count; $i++) {
        $name = "Windows $($j.Job): " + ($j.Want[$i].Name -split ' \(')[0]
        if ($i -ge $got.Count) { Add-Result $name $false 0 "not run"; continue }
        $file = "$($j.Out)-$($got[$i][2]).log"; $note = ""
        if ($got[$i][0] -ne "0") {
            $lines = @(Get-Content -LiteralPath $file -ErrorAction SilentlyContinue | Where-Object { "$_".Trim() })
            $lines | Where-Object { $_ -cmatch '^FAIL' } | Select-Object -First 10 | ForEach-Object { Write-Output "    $($j.Job): $_" }
            $note = "exit $($got[$i][0]); $($lines | Select-Object -Last 1) ($file)"
        }
        Add-Result $name ($got[$i][0] -eq "0") ([int]$got[$i][1]) $note
        $script:skips += @(Get-Content -LiteralPath $file -ErrorAction SilentlyContinue | Where-Object { $_ -cmatch '^(SKIP|skip )' } | ForEach-Object { "windows: $_" })
    }
}
if (-not $SkipWindows) {
    $wf = Read-WindowsWorkflow (Join-Path $root "build\prepush\ci-windows.yml")
    foreach ($e in $wf.Errors) { Write-Output "    ci-windows.yml, not understood: $e" }
    $vw = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path -LiteralPath $vw) { $vs = & $vw -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1; if ($vs) { $vcvars = Join-Path $vs "VC\Auxiliary\Build\vcvars64.bat" } }
    if ($wf.Errors.Count) { Add-Result "Windows: steps of ci-windows.yml" $false 0 "$($wf.Errors.Count) line(s) this script cannot run" }
    elseif (-not (Get-Command pwsh -ErrorAction SilentlyContinue)) { Add-Result "Windows: PowerShell 7" $false 0 "no pwsh on PATH; GitHub's steps start from it (winget install Microsoft.PowerShell)" }
    elseif (-not $vcvars) { Add-Result "Windows: Visual Studio" $false 0 "no C++ tools found" }
    elseif (-not (Remove-Copy $win)) { Add-Result "Windows: clean copy" $false 0 "an earlier copy cannot be removed (is it in use?): $win" }
    else {
        New-Item -ItemType Directory -Force -Path $win | Out-Null
        foreach ($x in $extra) {
            if (-not $wf.Jobs.Contains($x[0])) { $wf.Jobs[$x[0]] = New-Object System.Collections.ArrayList; [void]$wf.Jobs[$x[0]].Add([pscustomobject]@{ Name = ""; Uses = "ilammy/msvc-dev-cmd@v1"; Shell = ""; Env = @(); Run = ""; Zig = $false }) }
            [void]$wf.Jobs[$x[0]].Add([pscustomobject]@{ Name = $x[1]; Uses = ""; Shell = "pwsh"; Env = @(); Run = $x[2]; Zig = $x[3] })
        }
        Wait-WinJob (Start-WinJob "build" $wf.Jobs["build"] 0)
        if (@($results | Where-Object { $_[0] -like "Windows build*" -and -not $_[1] }).Count) { Add-Result "Windows: test jobs" $false 0 "not run: the compiler did not build" }
        else {
            $slot = 0; $jobs = @()
            foreach ($name in @($wf.Jobs.Keys | Where-Object { $_ -ne "build" })) {
                $j = Start-WinJob $name $wf.Jobs[$name] $slot; $slot++
                if ($Serial) { Wait-WinJob $j } else { $jobs += $j }
            }
            foreach ($j in $jobs) { Wait-WinJob $j }
        }
        foreach ($t in $temps) { if (-not (Remove-Copy $t)) { Write-Output "note: could not remove $t" } }
        $winSeconds = [int]$total.Elapsed.TotalSeconds
    }
}
else { $notRun += "Windows NOT run" }

if ($Serial) {
    if ($doLinux) { foreach ($p in "checks", "suites", "manifest") { Wait-Posix (Start-Linux $p 1) "Linux $p" }; Wait-LinuxSanitize (Start-LinuxSanitize) }
    if ($doMac) { Wait-Posix (Start-Mac) "Mac gate" }
    if ($doMacSlow) { Wait-MacSlow (Start-MacSlow) }
    if ($FullSanitize -and $doLinux) { $sanJob = Start-FullSanitize; Wait-FullSanitize $sanJob }
}
else {
    foreach ($j in $linux) { Wait-Posix $j "Linux $($j.Name.Substring(6))" }
    if ($linuxSan) { Wait-LinuxSanitize $linuxSan }
    if ($macJob) { Wait-Posix $macJob "Mac gate" }
    if ($macSlow) { Wait-MacSlow $macSlow }
    if ($sanJob) { Wait-FullSanitize $sanJob }
    $notRun += "speed budgets not timed (-Serial times them)"
}

# A part that was to run and left no result is a failure, whatever went wrong.
$have = @($results | ForEach-Object { $_[0] })
$must = @(); if ($doLinux) { $must += "Linux checks", "Linux suites", "Linux manifest", "Linux sanitizers" }; if ($doMac) { $must += "Mac gate" }; if ($doMacSlow) { $must += "Mac suites, slowed" }
foreach ($m in $must) { if ($have -notcontains $m) { Add-Result $m $false 0 "no result was recorded" } }
if (-not $SkipWindows -and -not @($have | Where-Object { $_ -like "Windows paths*" }).Count -and -not @($results | Where-Object { $_[0] -like "Windows*" -and -not $_[1] }).Count) { Add-Result "Windows" $false 0 "no result was recorded" }

foreach ($s in ($skips | Sort-Object -Unique)) { Write-Output "SKIPPED $s" }
$bad = @($results | Where-Object { -not $_[1] } | ForEach-Object { $_[0] })
$secs = [int]$total.Elapsed.TotalSeconds
$tail = "$($notRun -join '; '); $($skips.Count) skip line(s); ${secs}s"
if ($results.Count -eq 0) { $line = "PREPUSH: FAIL (nothing ran); $tail"; Add-Content -LiteralPath $summary -Value $line; Write-Output $line; exit 1 }
# Copies are kept after a failure, to look at build\gate.log or build\winsuites.log in them (Windows: %TEMP%\hua-prepush-win<tag>\<job>).
if (-not $bad.Count) {
    Remove-Item -LiteralPath $bundle -Force -ErrorAction SilentlyContinue
    if (-not (Remove-Copy $win)) { Write-Output "note: could not remove $win" }
    if ($doLinux) { & wsl.exe -- bash -c "rm -rf ~/hooah-prepush$Tag-checks ~/hooah-prepush$Tag-suites ~/hooah-prepush$Tag-manifest ~/hooah-prepush$Tag-san" }
    if ($sanJob) { & wsl.exe -- bash -c "rm -rf ~/hooah-sanitize$Tag" }
    if ($doMac) { $sshArgs = @("-o", "BatchMode=yes"); if ($MacKeyAlias) { $sshArgs += @("-o", "HostKeyAlias=$MacKeyAlias") }; & ssh @sshArgs $Mac "cd $MacDir && rm -rf prepush$Tag prepush-slow$Tag mac$Tag.bundle mac$Tag.sh mac-slow$Tag.bundle mac-slow$Tag.sh" }
}
if ($bad.Count) { $line = "PREPUSH: FAIL at $head ($($bad.Count) of $($results.Count): $($bad -join ', ')); $tail"; Add-Content -LiteralPath $summary -Value $line; Write-Output $line; exit 1 }
Write-Output "commit $full"
if ($winSeconds) { Write-Output "Windows ${winSeconds}s (Linux and Mac times are on their gate lines); logs: $logs" } else { Write-Output "logs: $logs" }
$partial = @($notRun | Where-Object { $_ -match 'NOT run' }).Count -gt 0
$line = "PREPUSH: $(if ($partial) { 'PARTIAL PASS' } else { 'PASS' }) at $head ($($results.Count) checks); $tail"
Add-Content -LiteralPath $summary -Value $line
Write-Output $line
# a full pass is recorded under its commit, so the push hook does not run the same check again
if (-not $partial) {
    $passes = if ($env:HUA_PREPUSH_PASSES) { $env:HUA_PREPUSH_PASSES } else { Join-Path $env:USERPROFILE ".hooah-prepush" }
    New-Item -ItemType Directory -Force $passes | Out-Null
    [IO.File]::WriteAllText((Join-Path $passes $full), "$line`n")
}
exit 0
