# Windows only: runs the run.ps1 of each Windows suite and prints one PASS/FAIL line per suite, then a summary line.
# A suite fails when its run.ps1 exits non-zero or prints a line starting with FAIL. The full output is in build\winsuites.log.
# Needs bin\hua.exe built first (tools\winverify.ps1 does that). First Windows run PASS Dec 20 2026 (7 suites, 0 failed).
$ErrorActionPreference = "Continue"
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location -LiteralPath $root
New-Item -ItemType Directory -Force -Path build | Out-Null
$log = Join-Path $root "build\winsuites.log"
"" | Set-Content -LiteralPath $log
$suites = @("review_fixes", "silent20", "silent22", "silent23", "silent24", "silent25", "silent26", "modroot", "rtcache", "patch_compact", "frontflags", "patch_strict", "split_units", "build_locked_win", "mcp_parity", "ui_real", "bootstrap_win", "fs_copy_win", "fs_unzip_win", "fs_err_win", "proc_env_win", "proc_rw_win", "net_win", "http_win", "signal_win", "stack_limit_win", "diag_flags_win", "native_plugin_win", "toolchain_win", "cold2", "junction_win", "reparse_win", "batch1", "defer", "rulevalues", "inline", "eachrule", "nested_patterns", "cell", "buffer", "batch2", "l4", "apps_bugs1", "fs_confined", "http_same", "http_reply", "silent_wrong", "inplace", "verify", "big_tests", "link_long_win", "mcp_confine", "child_procs", "folder_test", "detached", "sha", "sqlite_plugin", "win_names", "additions", "open_default", "secrets_plugin", "crypto_plugin", "os_plugins", "events", "plugin_threads", "plugin_window", "read_bytes", "sound_caps", "local_socks", "stream_plugin", "plugin_action", "generics", "launcher_win", "m3_pinning_win", "m4_tools_win")
$failed = 0
foreach ($s in $suites) {
    $f = Join-Path $root "compiler\tests\$s\run.ps1"
    if (-not (Test-Path -LiteralPath $f)) { Write-Output "FAIL $s (no run.ps1)"; $failed++; continue }
    $out = @(& powershell -NoProfile -ExecutionPolicy Bypass -File $f 2>&1 | ForEach-Object { "$_" })
    $rc = $LASTEXITCODE
    "=== $s (exit $rc)" | Add-Content -LiteralPath $log
    $out | Add-Content -LiteralPath $log
    $bad = @($out | Where-Object { $_ -match '^FAIL' })
    $skips = @($out | Where-Object { $_ -match '^SKIP' })
    if ($rc -ne 0 -or $bad.Count -gt 0) { Write-Output "FAIL $s (exit $rc, $($bad.Count) FAIL line(s)): $(($bad | Select-Object -First 1))"; $failed++ }
    elseif ($skips.Count -gt 0) {
        if ($s -eq "rtcache") { Write-Output "$(($skips | Select-Object -First 1))" }
        else { Write-Output "FAIL $s (unexpected skip): $(($skips | Select-Object -First 1))"; $failed++ }
    }
    else { Write-Output "PASS $s" }
}
if ($suites.Count -gt 0 -and $failed -eq 0) { Write-Output "WINSUITES: PASS ($($suites.Count) suites, 0 failed)"; exit 0 }
Write-Output "WINSUITES: FAIL ($($suites.Count) suites, $failed failed; see build\winsuites.log)"; exit 1
