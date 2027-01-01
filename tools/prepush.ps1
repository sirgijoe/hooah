# One answer before a push: tests the committed HEAD on Windows, Linux (WSL) and a Mac over SSH, all at the same time.
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\prepush.ps1                        full run
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\prepush.ps1 -Tests generics,events quick run while coding
# Each system builds from a clean copy of the commit; nothing built in this folder is copied in, and uncommitted files are
# not tested. Windows runs the steps of .github\workflows\ci-windows.yml, Linux runs tools/gate and tools/proof/sanitize.sh,
# the Mac runs tools/gate inside ~/hooah-test.
# The Linux sanitizer step runs next to the Linux gate, in a second Linux copy with its own temporary folder (-Serial: after it).
# The Mac is named by -Mac or the environment variable HUA_PREPUSH_MAC (user@host); HUA_PREPUSH_MAC_KEYALIAS, if set, is
# passed to ssh as HostKeyAlias. A system that cannot be tested is a FAIL unless it is left out with -SkipWindows,
# -SkipLinux or -SkipMac (the result is then PARTIAL PASS).
# -FullSanitize also runs every pass fixture with a sanitized runtime, and the whole manifest with a sanitized compiler, in a
# further Linux copy next to the gate. It needs a few GB of memory and adds to the load.
# The speed budgets are not timed when the systems run side by side (the load would fail them); -Serial times them.
# Logs: build\prepush\. Exit 0 pass or partial pass, 1 fail, 2 not started.
param(
    [string]$Mac = $env:HUA_PREPUSH_MAC,
    [string]$MacKeyAlias = $env:HUA_PREPUSH_MAC_KEYALIAS,
    [int]$WinJ = 0, [int]$LinuxJ = 8, [int]$MacJ = 4,
    [switch]$Serial, [switch]$FullSanitize, [switch]$SkipWindows, [switch]$SkipLinux, [switch]$SkipMac,
    [string[]]$Tests = @()
)
$ErrorActionPreference = "Continue"
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location -LiteralPath $root

# Jobs on Windows: by the size of the PC (28 threads: manifest 12, suites 8). GitHub runners are small and use 4.
if ($WinJ -lt 1) { $WinJ = [Math]::Max(4, [Math]::Min(12, [int]([Environment]::ProcessorCount / 2))) }
$SuiteJ = [Math]::Min(8, $WinJ)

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
& git bundle create $bundle HEAD 2>$null
if ($LASTEXITCODE -ne 0) { Write-Output "PREPUSH: not started (git bundle failed)"; exit 2 }
Write-Output "PREPUSH: testing commit $head$(if ($dirty.Count) { "; $($dirty.Count) uncommitted or untracked file(s) are NOT tested" })"

$total = [Diagnostics.Stopwatch]::StartNew()
$results = @()   # each: name, ok, seconds
$skips = @()
function Add-Result($name, $ok, $secs, $note) {
    $script:results += , @($name, $ok, $secs)
    Write-Output ("{0,-40} {1,-7} {2,5}s  {3}" -f $name, $(if ($ok) { "ok" } else { "FAILED" }), $secs, $note)
}
# rd, not Remove-Item: PowerShell 5.1 stops at a reparse point of an unknown kind (a test makes one) and leaves the whole copy.
function Remove-Copy($path) {
    if (Test-Path -LiteralPath $path) { & cmd /d /c rd /s /q "$path" 2>$null }
    -not (Test-Path -LiteralPath $path)
}
function Write-Script($path, $lines) { [System.IO.File]::WriteAllText($path, (($lines -join "`n") + "`n")) }

# The POSIX part, the same for Linux and the Mac: a fresh clone of the bundle, the gate, and what it skipped.
function Get-PosixScript($bundlePath, $dir, $jobs, [switch]$Budget) {
    $lines = @("rm -rf $dir && git clone -q $bundlePath $dir && cd $dir || { echo 'could not clone'; exit 1; }")
    if (-not $Serial) { $lines += "export CI=1" }   # tools/budget.hua then does not time
    $lines += "export GITHUB_ACTIONS=true"   # the runners print error annotations under it, and tests must cope with that
    # GitHub's runners have no bundled zig, so they build with the installed cc (gcc, Apple clang): hide ours the same way.
    $lines += @('export HUA_TOOLCHAIN_DIR="$PWD/build/no-toolchain"',
        'HUA_TOOLS=tools; . tools/cc.sh; hua_cc_select && echo "C compiler: $HUA_CC_ID"')
    $lines += @("sh tools/gate -j $jobs", 'gate=$?', "grep -hE '^(SKIP|skip )|: SKIP' build/gate.log | sort -u | sed 's/^/skipped: /'")
    # the program size limits are for the bundled zig, so they are checked with it in a step of their own (Linux)
    if ($Budget) { $lines += 'env -u HUA_TOOLCHAIN_DIR sh hua.sh run tools/budget.hua -- --no-timing || gate=1' }
    $lines += 'echo "gate exit: $gate"'
    $lines
}
function ConvertTo-WslPath($p) { "/mnt/" + $p.Substring(0, 1).ToLower() + ($p.Substring(2) -replace "\\", "/") }
function Start-Logged($exe, $arguments, $name) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $p = Start-Process -FilePath $exe -ArgumentList $arguments -NoNewWindow -PassThru -RedirectStandardOutput (Join-Path $logs "$name.log") -RedirectStandardError (Join-Path $logs "$name.err")
    $null = $p.Handle   # without this, the times of a process that has ended cannot be read
    @{ Process = $p; Watch = $sw; Name = $name }
}
function Start-LinuxScript($name, $lines) {
    $sh = Join-Path $logs "$name.sh"
    Write-Script $sh $lines
    # Under WSLg /tmp/.X11-unix is read-only and the window tests would skip: give this run its own, in a private mount namespace.
    & wsl.exe -- bash -c 'test ! -d /tmp/.X11-unix || test -w /tmp/.X11-unix'
    if ($LASTEXITCODE -eq 0) { return Start-Logged "wsl.exe" @("--", "bash", "`"$(ConvertTo-WslPath $sh)`"") $name }
    $user = "$(& wsl.exe -- id -un)".Trim()
    $wrap = Join-Path $logs "$name-x11.sh"
    Write-Script $wrap @('mount -t tmpfs -o mode=1777 tmpfs /tmp/.X11-unix && exec su - "$1" -c "bash ''$2''"')
    Start-Logged "wsl.exe" @("-u", "root", "--", "unshare", "-m", "--", "sh", "`"$(ConvertTo-WslPath $wrap)`"", $user, "`"$(ConvertTo-WslPath $sh)`"") $name
}
function Start-Linux {
    Start-LinuxScript "linux" (Get-PosixScript "'$(ConvertTo-WslPath $bundle)'" '$HOME/hooah-prepush' $LinuxJ -Budget)
}
# The sanitizer step, in its own copy, set up as the gate's: same compiler, same variables. Its own TMPDIR, because some
# fixtures use a fixed name in it and the gate runs the same fixtures at the same time.
function Start-LinuxSanitize {
    $lines = @("rm -rf `"`$HOME/hooah-prepush-san`" && git clone -q '$(ConvertTo-WslPath $bundle)' `"`$HOME/hooah-prepush-san`" && cd `"`$HOME/hooah-prepush-san`" || { echo 'could not clone'; exit 1; }")
    if (-not $Serial) { $lines += "export CI=1" }
    $lines += @('export GITHUB_ACTIONS=true HUA_TOOLCHAIN_DIR="$PWD/build/no-toolchain"',
        'TMPDIR=$(mktemp -d /tmp/hua-prepush-san.XXXXXX) || exit 1; export TMPDIR; trap ''rm -rf "$TMPDIR"'' EXIT',
        'sh ./bootstrap.sh >build.log 2>&1 || { echo "sanitize: FAIL bootstrap"; tail -n 5 build.log; exit 1; }',
        "sh tools/proof/sanitize.sh 12", 'echo "sanitize exit: $?"')
    Start-LinuxScript "linux-sanitize" $lines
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
        "rm -rf `"`$HOME/hooah-sanitize`" && git clone -q '$(ConvertTo-WslPath $bundle)' `"`$HOME/hooah-sanitize`" && cd `"`$HOME/hooah-sanitize`" || { echo 'could not clone'; exit 1; }",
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
function Start-Mac {
    $sh = Join-Path $logs "mac.sh"
    # ssh brings no language setting; GitHub's Mac has one, and there the shell counts characters, not bytes
    Write-Script $sh (@("export LANG=en_US.UTF-8") + (Get-PosixScript '$HOME/hooah-test/prepush.bundle' '$HOME/hooah-test/prepush' $MacJ))
    $opts = "-o BatchMode=yes -o ServerAliveInterval=30" + $(if ($MacKeyAlias) { " -o HostKeyAlias=$MacKeyAlias" })
    $cmd = Join-Path $logs "mac.cmd"
    [System.IO.File]::WriteAllLines($cmd, [string[]]@(
            "@echo off",
            "ssh $opts $Mac `"mkdir -p hooah-test`" || exit /b 1",
            "scp -q $opts `"$bundle`" ${Mac}:hooah-test/prepush.bundle || exit /b 1",
            "scp -q $opts `"$sh`" ${Mac}:hooah-test/prepush.sh || exit /b 1",
            "ssh $opts $Mac `"sh hooah-test/prepush.sh`""))
    Start-Logged "cmd.exe" @("/d", "/c", "`"$cmd`"") "mac"
}
function Wait-Posix($job, $title, $noSkip) {
    $job.Process.WaitForExit()
    $out = @(Get-Content -LiteralPath (Join-Path $logs "$($job.Name).log") -ErrorAction SilentlyContinue | ForEach-Object { $_ -replace "`0", "" })
    $gate = "$($out | Where-Object { $_ -match '^GATE: ' } | Select-Object -Last 1)"
    $ok = ($out -contains "gate exit: 0") -and ($gate -match '^GATE: PASS')
    $out | Where-Object { $_ -match 'FAILED|^over:|NOT CHECKED' } | ForEach-Object { Write-Output "    $($job.Name): $_" }
    $script:skips += @($out | Where-Object { $_ -match '^skipped: ' } | ForEach-Object { "$($job.Name): $($_.Substring(9))" })
    $secs = 0; try { $secs = [int]($job.Process.ExitTime - $job.Process.StartTime).TotalSeconds } catch { }   # a time never costs a result
    $refused = @($out | Where-Object { $_ -match "^skipped: SKIP ($noSkip)\b" })   # ci.yml fails these when skipped
    if ($refused.Count) { $ok = $false; $refused | ForEach-Object { Write-Output "    $($job.Name): GitHub fails on this: $($_.Substring(9))" } }
    Add-Result "$title gate" $ok $secs $(if ($gate) { $gate } else { "no result; see build\prepush\$($job.Name).log and .err" })
}

$linux = $null; $linuxSan = $null; $macJob = $null; $sanJob = $null
$linuxNoSkip = "ui_real|ui_keys|postgres_plugin"
$notRun = @()
if ($SkipLinux) { $notRun += "Linux NOT run" }
elseif (-not (Get-Command wsl.exe -ErrorAction SilentlyContinue)) { Add-Result "Linux gate" $false 0 "no wsl.exe (-SkipLinux leaves it out)" }
if ($SkipMac) { $notRun += "Mac NOT run" }
elseif (-not $Mac) { Add-Result "Mac gate" $false 0 "no Mac named: set HUA_PREPUSH_MAC (-SkipMac leaves it out)" }
$doLinux = -not $SkipLinux -and [bool](Get-Command wsl.exe -ErrorAction SilentlyContinue)
$doMac = -not $SkipMac -and [bool]$Mac
if (-not $Serial) {
    if ($doLinux) { $linux = Start-Linux; $linuxSan = Start-LinuxSanitize }
    if ($doMac) { $macJob = Start-Mac }
    if ($FullSanitize -and $doLinux) { $sanJob = Start-FullSanitize }
}

# Windows: the steps of ci-windows.yml, in a clean clone.
if (-not $SkipWindows) {
    # GitHub's Windows runner has no bundled zig and builds with Visual Studio; do the same. (Parallel zig builds also collided in its cache.)
    $env:HUA_CC = "msvc"
    $env:GITHUB_ACTIONS = "true"   # as on GitHub's runner
    $win = Join-Path $env:TEMP "hua-prepush-win"
    $gone = Remove-Copy $win
    if ($gone) { & git clone -q $bundle $win 2>$null }
    if (-not $gone) { Add-Result "Windows: clean copy" $false 0 "an earlier copy cannot be removed (is it in use?): $win" }
    elseif ($LASTEXITCODE -ne 0) { Add-Result "Windows: clean copy" $false 0 "git clone failed" }
    else {
        $hua = "hua.cmd"; $ps = "powershell -NoProfile -ExecutionPolicy Bypass -File"
        $log = { param($n) Join-Path $logs "win-$n.log" }
        $steps = @(
            @("bootstrap", "build from the C seed", ".\bootstrap.cmd"),
            @("rebuild", "compiler reproduces itself, seed current", ".\compiler\rebuild.cmd -Install", {
                    if (-not (Select-String -LiteralPath (& $log "rebuild") -Pattern "self-hosting verified" -Quiet)) { "no `"self-hosting verified`" line" }
                    elseif (Select-String -LiteralPath (& $log "rebuild") -Pattern "differs from gen2" -Quiet) { "the committed seed is stale" } }),
            @("keys", "key table, three keyboards", "$ps compiler\tests\ui_keys\run.ps1 -Layouts"),
            @("policy", "repo language policy", ".\$hua run tools/check_lang_policy.hua"),
            @("strict", "compiler strict check", ".\$hua check --strict compiler/src/main.hua"),
            @("repo", "strict check, every .hua file", ".\$hua run tools/check_repo_hua.hua"),
            @("unicode", "unicode data byte-identical", ".\$hua run plugins/unicode/tools/gen_data.hua -- plugins/unicode/tools/ucd build/unidata_prepush.bin 17.0.0", {
                    if ((Get-FileHash plugins/unicode/data/unidata.bin).Hash -ne (Get-FileHash build/unidata_prepush.bin).Hash) { "unidata.bin mismatch" } }),
            @("mcp", "mcp parity and refusals", "$ps compiler\tests\mcp_parity\run.ps1"),
            @("suites", "Windows suites", "set `"PSModulePath=$ps7;%PSModulePath%`"&& $ps tools\run_winsuites.ps1 -j $SuiteJ"),
            @("manifest", "manifest fixtures", "set HUA_TEST_TIMEOUT=120&& $ps tools\run_manifest.ps1 -j $WinJ")
        )
        # GitHub starts the suites from PowerShell 7, whose module folders Windows PowerShell cannot load. Stand in for that.
        $ps7 = Join-Path $logs "ps7-stand-in\PowerShell\7\Modules"
        New-Item -ItemType Directory -Force -Path "$ps7\Microsoft.PowerShell.Security" | Out-Null
        Write-Script "$ps7\Microsoft.PowerShell.Security\Microsoft.PowerShell.Security.psd1" @("@{ ModuleVersion='7.0.0.0'; CompatiblePSEditions=@('Core'); PowerShellVersion='7.0'; GUID='a94c8c7e-9810-47c0-b8af-65089c13a35a'; CmdletsToExport=@('Get-Acl','Set-Acl') }")
        Push-Location -LiteralPath $win
        $built = $true
        foreach ($s in $steps) {
            if (-not $built) { Add-Result "Windows: $($s[1])" $false 0 "not run: the compiler did not build"; continue }
            $file = & $log $s[0]
            $sw = [Diagnostics.Stopwatch]::StartNew()
            cmd /d /c "$($s[2]) > `"$file`" 2>&1"
            $rc = $LASTEXITCODE; $why = ""
            if ($rc -eq 0 -and $s.Count -gt 3) { $why = & $s[3]; if ($why) { $rc = 1 } }
            $last = @(Get-Content -LiteralPath $file -ErrorAction SilentlyContinue | Where-Object { "$_".Trim() } | Select-Object -Last 1)
            Add-Result "Windows: $($s[1])" ($rc -eq 0) ([int]$sw.Elapsed.TotalSeconds) $(if ($rc -ne 0) { "exit $rc; $why $last (build\prepush\win-$($s[0]).log)" } else { "" })
            if ($rc -ne 0 -and ($s[0] -eq "bootstrap" -or $s[0] -eq "rebuild")) { $built = $false }
        }
        Pop-Location
        $winSeconds = [int]$total.Elapsed.TotalSeconds
        foreach ($f in (Join-Path $win "build\winsuites.log"), (& $log "manifest")) {
            $script:skips += @(Get-Content -LiteralPath $f -ErrorAction SilentlyContinue | Where-Object { $_ -match '^(SKIP|skip )' } | ForEach-Object { "windows: $_" })
        }
    }
}
else { $notRun += "Windows NOT run" }

if ($Serial) {
    if ($doLinux) { $linux = Start-Linux; Wait-Posix $linux "Linux" $linuxNoSkip; $linuxSan = Start-LinuxSanitize; Wait-LinuxSanitize $linuxSan }
    if ($doMac) { $macJob = Start-Mac; Wait-Posix $macJob "Mac" "ui_keys" }
    if ($FullSanitize -and $doLinux) { $sanJob = Start-FullSanitize; Wait-FullSanitize $sanJob }
}
else {
    if ($linux) { Wait-Posix $linux "Linux" $linuxNoSkip }
    if ($linuxSan) { Wait-LinuxSanitize $linuxSan }
    if ($macJob) { Wait-Posix $macJob "Mac" "ui_keys" }
    if ($sanJob) { Wait-FullSanitize $sanJob }
    $notRun += "speed budgets not timed (-Serial times them)"
}

# A system that was to be tested and left no gate result is a failure, whatever went wrong.
$have = @($results | ForEach-Object { $_[0] })
if ($doLinux -and $have -notcontains "Linux gate") { Add-Result "Linux gate" $false 0 "no result was recorded" }
if ($doLinux -and $have -notcontains "Linux sanitizers") { Add-Result "Linux sanitizers" $false 0 "no result was recorded" }
if ($doMac -and $have -notcontains "Mac gate") { Add-Result "Mac gate" $false 0 "no result was recorded" }

foreach ($s in ($skips | Sort-Object -Unique)) { Write-Output "SKIPPED $s" }
$bad = @($results | Where-Object { -not $_[1] } | ForEach-Object { $_[0] })
$secs = [int]$total.Elapsed.TotalSeconds
$tail = "$($notRun -join '; '); $($skips.Count) skip line(s); ${secs}s"
if ($results.Count -eq 0) { Write-Output "PREPUSH: FAIL (nothing ran); $tail"; exit 1 }
# Copies are kept after a failure, to look at build\gate.log or build\winsuites.log in them.
if (-not $bad.Count) {
    Remove-Item -LiteralPath $bundle -Force -ErrorAction SilentlyContinue
    $copy = Join-Path $env:TEMP "hua-prepush-win"
    if (-not (Remove-Copy $copy)) { Write-Output "note: could not remove $copy" }
    if ($doLinux) { & wsl.exe -- bash -c 'rm -rf "$HOME/hooah-prepush" "$HOME/hooah-prepush-san"' }
    if ($sanJob) { & wsl.exe -- bash -c 'rm -rf "$HOME/hooah-sanitize"' }
    if ($doMac) { $sshArgs = @("-o", "BatchMode=yes"); if ($MacKeyAlias) { $sshArgs += @("-o", "HostKeyAlias=$MacKeyAlias") }; & ssh @sshArgs $Mac "rm -rf hooah-test/prepush hooah-test/prepush.bundle hooah-test/prepush.sh" }
}
if ($bad.Count) { Write-Output "PREPUSH: FAIL at $head ($($bad.Count) of $($results.Count): $($bad -join ', ')); $tail"; exit 1 }
Write-Output "commit $full"
if ($winSeconds) { Write-Output "Windows ${winSeconds}s (Linux and Mac times are on their gate lines); logs: $logs" } else { Write-Output "logs: $logs" }
$partial = @($notRun | Where-Object { $_ -match 'NOT run' }).Count -gt 0
$line = "PREPUSH: $(if ($partial) { 'PARTIAL PASS' } else { 'PASS' }) at $head ($($results.Count) checks); $tail"
Write-Output $line
# a full pass is recorded under its commit, so the push hook does not run the same check again
if (-not $partial) {
    $passes = if ($env:HUA_PREPUSH_PASSES) { $env:HUA_PREPUSH_PASSES } else { Join-Path $env:USERPROFILE ".hooah-prepush" }
    New-Item -ItemType Directory -Force $passes | Out-Null
    [IO.File]::WriteAllText((Join-Path $passes $full), "$line`n")
}
exit 0
