# Windows only: runs the run.ps1 of each Windows suite and prints one PASS/FAIL line per suite, then a summary line.
# A suite fails when its run.ps1 exits non-zero or prints a line starting with FAIL. The full output is in build\winsuites.log.
# Needs bin\hua.exe built first (bootstrap.cmd does that). First Windows run PASS Dec 20 2026 (7 suites, 0 failed).
# Not listed (another suite runs it): cold2_patch (cold2 calls it).
# With HUA_STRICT_SKIPS set (the local pre-push check) a suite also fails when it says it left something out that GitHub's runner
# tests, and a program that runner has and this PC lacks fails the run; tools\skips.txt lists both.
# -Only a,b runs just those suites of the list and ends with a PARTIAL line, never PASS (tools/check_changed.sh uses it).
# -j N runs up to N suites at once (default 1), the longest started first. Suites in $alone never share the machine: they watch the console or a window,
# time something, or change the toolchain or build folder. They run afterwards, one at a time, in list order.
param([Alias("j")][ValidateRange(1, 32)][int]$Jobs = 1, [string]$Only = "")
$ErrorActionPreference = "Continue"
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location -LiteralPath $root
New-Item -ItemType Directory -Force -Path build | Out-Null
$log = Join-Path $root "build\winsuites.log"
"" | Set-Content -LiteralPath $log
$suites = @("review_fixes", "run_bytes_win", "cache_keep", "silent20", "silent22", "silent23", "silent24", "silent25", "silent26", "modroot", "rtcache", "patch_compact", "frontflags", "patch_strict", "split_units", "build_locked_win", "mcp_parity", "ui_real", "bootstrap_win", "fs_copy_win", "fs_unzip_win", "fs_err_win", "proc_env_win", "proc_rw_win", "net_win", "http_win", "signal_win", "stack_limit_win", "diag_flags_win", "native_plugin_win", "toolchain_win", "cold2", "junction_win", "reparse_win", "batch1", "defer", "rulevalues", "inline", "eachrule", "nested_patterns", "cell", "buffer", "batch2", "l4", "apps_bugs1", "fs_confined", "fault_report", "http_same", "http_reply", "silent_wrong", "inplace", "verify", "big_tests", "big_literals", "link_long_win", "mcp_confine", "child_procs", "folder_test", "detached", "sha", "sqlite_plugin", "win_names", "additions", "open_default", "secrets_plugin", "crypto_plugin", "os_plugins", "events", "plugin_threads", "plugin_window", "read_bytes", "sound_caps", "local_socks", "stream_plugin", "plugin_action", "generics", "launcher_win", "m3_pinning_win", "m4_tools_win", "ui_keys")
$total = $suites.Count
if ($Only) {
    $pick = @($Only -split ',' | Where-Object { $_ })
    $unknown = @($pick | Where-Object { $suites -notcontains $_ })
    if ($unknown.Count) { Write-Output "run_winsuites: not in the suite list: $($unknown -join ', ')"; exit 2 }
    $suites = @($suites | Where-Object { $pick -contains $_ })
}
# The longest start first, so none of them is the last to begin (times on GitHub's Windows runner, Jan 2027).
$long = @("big_literals", "crypto_plugin", "stream_plugin", "os_plugins", "sqlite_plugin", "link_long_win", "mcp_confine", "l4", "win_names", "folder_test", "child_procs", "detached", "defer")
$suites = @($long | Where-Object { $suites -contains $_ }) + @($suites | Where-Object { $long -notcontains $_ })
$failed = 0; $gaps = @()
# the first line in which a suite says it left something out and tools\skips.txt does not allow it (only with HUA_STRICT_SKIPS)
$rules = @(); if ($env:HUA_STRICT_SKIPS) { $rules = @(Get-Content -LiteralPath (Join-Path $root "tools\skips.txt")) }
function Get-LeftOut($s, $out) {
    if (-not $env:HUA_STRICT_SKIPS) { return "" }
    $ok = @($rules | Where-Object { $_ -match '^(?:allow|gap) +(windows|all) +(\S+) +(.+)$' -and ($Matches[2] -eq $s -or $Matches[2] -eq '*') } | ForEach-Object { ($_ -split ' +', 4)[3].Trim() })
    foreach ($l in $out) {
        if ($l -cnotmatch '^(SKIP|skip )' -and -not ($l -cmatch '^note' -and $l -cmatch 'skipped|not installed|not available|NotAvailable|NOT tested|not run|left out|cannot be made|checked only')) { continue }
        if (-not @($ok | Where-Object { $l.Contains($_) }).Count) { return $l }
        if (@($rules | Where-Object { $_ -match '^gap +(windows|all) +(\S+) +(.+)$' -and ($Matches[2] -eq $s -or $Matches[2] -eq '*') -and $l.Contains($Matches[3].Trim()) }).Count) { $script:gaps += "SKIP ${s}: tested on GitHub only: $l" }
    }
    ""
}
$alone = @("ui_keys", "rtcache", "build_locked_win", "bootstrap_win", "toolchain_win", "signal_win", "events", "ui_real", "plugin_window", "sound_caps", "launcher_win", "m4_tools_win")
function Report($s, $out, $rc, $secs) {
    "=== $s (exit $rc, ${secs}s)" | Add-Content -LiteralPath $log
    $out | Add-Content -LiteralPath $log
    $bad = @($out | Where-Object { $_ -match '^FAIL' })
    $skips = @($out | Where-Object { $_ -match '^SKIP' })
    $left = Get-LeftOut $s $out
    if ($rc -ne 0 -or $bad.Count -gt 0) {
        Write-Output "FAIL $s (exit $rc, $($bad.Count) FAIL line(s), ${secs}s): $(($bad | Select-Object -First 1))"; $script:failed++
        if ($env:GITHUB_ACTIONS) { Write-Output "::error title=$s::$(if ($bad.Count) { ($bad | Select-Object -First 5) -join ' | ' } else { ($out | Select-Object -Last 5) -join ' | ' })" }
    }
    elseif ($left) { Write-Output "FAIL $s (left out here, and GitHub's runner tests it, ${secs}s): $left"; $script:failed++ }
    elseif ($skips.Count -gt 0 -and $s -ne "rtcache") { Write-Output "FAIL $s (unexpected skip, ${secs}s): $(($skips | Select-Object -First 1))"; $script:failed++ }
    elseif ($skips.Count -gt 0) { Write-Output "$(($skips | Select-Object -First 1)) (${secs}s)" }
    else { Write-Output "PASS $s (${secs}s)" }
}
# Started from PowerShell 7 (GitHub's shell), a child that Start-Process opens inherits 7's module folders, and Windows
# PowerShell then cannot load its own modules (Get-Acl answers nothing). Leave those folders out.
$env:PSModulePath = @($env:PSModulePath -split ';' | Where-Object { $_ -notmatch '\\(PowerShell|microsoft\.powershell_[^\\]+)\\(7[^\\]*\\)?Modules' }) -join ';'
$queue = New-Object System.Collections.Queue
$serial = @()
foreach ($s in $suites) {
    if (-not (Test-Path -LiteralPath (Join-Path $root "compiler\tests\$s\run.ps1"))) { Write-Output "FAIL $s (no run.ps1)"; $failed++ }
    elseif ($Jobs -gt 1 -and $alone -notcontains $s) { $queue.Enqueue($s) }
    else { $serial += $s }
}
$parDir = Join-Path $root "build\winsuites_par"
if ($queue.Count) { New-Item -ItemType Directory -Force -Path $parDir | Out-Null }
$running = @()
while ($queue.Count -or $running.Count) {
    while ($queue.Count -and $running.Count -lt $Jobs) {
        $s = $queue.Dequeue()
        $f = Join-Path $root "compiler\tests\$s\run.ps1"
        $p = Start-Process powershell -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$f`"" -NoNewWindow -PassThru -RedirectStandardOutput "$parDir\$s.out" -RedirectStandardError "$parDir\$s.err"
        $null = $p.Handle   # without this, ExitCode is empty once the process has gone
        $running += @{ Name = $s; Process = $p; Watch = [Diagnostics.Stopwatch]::StartNew() }
    }
    Start-Sleep -Milliseconds 200
    foreach ($r in @($running | Where-Object { $_.Process.HasExited })) {
        $out = @(Get-Content -LiteralPath "$parDir\$($r.Name).out", "$parDir\$($r.Name).err" -ErrorAction SilentlyContinue)
        Report $r.Name $out $r.Process.ExitCode ([int]$r.Watch.Elapsed.TotalSeconds)
        $running = @($running | Where-Object { $_.Name -ne $r.Name })
    }
}
foreach ($s in $serial) {
    $f = Join-Path $root "compiler\tests\$s\run.ps1"
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $out = @(& powershell -NoProfile -ExecutionPolicy Bypass -File $f 2>&1 | ForEach-Object { "$_" })
    Report $s $out $LASTEXITCODE ([int]$sw.Elapsed.TotalSeconds)
}
$gaps | Sort-Object -Unique | ForEach-Object { Write-Output $_ }
foreach ($r in $rules) {
    if ($r -match '^need +(windows|all) +(\S+)' -and -not (Get-Command $Matches[2] -CommandType Application -ErrorAction SilentlyContinue)) { Write-Output "FAIL: GitHub's runner has $($Matches[2]) and this PC does not"; $failed++ }
}
if ($Only -and $suites.Count -gt 0 -and $failed -eq 0) { Write-Output "WINSUITES: PARTIAL, no failure ($($suites.Count) of $total suites ran)"; exit 0 }
if ($suites.Count -gt 0 -and $failed -eq 0) { Write-Output "WINSUITES: PASS ($($suites.Count) suites, 0 failed)"; exit 0 }
Write-Output "WINSUITES: FAIL ($($suites.Count) suites, $failed failed; see build\winsuites.log)"; exit 1
