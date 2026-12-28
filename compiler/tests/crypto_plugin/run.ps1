# The crypto plugin on Windows: its unit tests, a program with `tls` and `crypto`, the time of the default password hash, and the symbol
# audit. The Linux and macOS twin is run.sh, which also makes fresh keys with openssl and runs the sanitizers.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$env:HUA_PLUGIN_ROOT = Join-Path $Root "plugins"
$fail = 0
foreach ($t in "plugins\crypto\tests\all.hua", "compiler\tests\crypto_plugin\both.hua") {
    $o = @(& .\hua.cmd test $t 2>&1 | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0) { Write-Output "FAIL crypto_plugin (Windows): ${t}: $($o -join ' | ')"; $fail = 1 }
}
$o = @(& .\hua.cmd run compiler\tests\crypto_plugin\speed.hua 2>&1 | ForEach-Object { "$_" })
$ms = -1
if ($LASTEXITCODE -eq 0 -and $o.Count -eq 5) { $ms = @($o | ForEach-Object { [int]$_ } | Sort-Object)[2] }
if ($ms -lt 20 -or $ms -gt 3000) { Write-Output "FAIL crypto_plugin (Windows): speed.hua: $($o -join ' | ')"; $fail = 1 }
foreach ($p in "crypto", "tls") {
    $au = @(& powershell -NoProfile -ExecutionPolicy Bypass -File tools\plugin_audit.ps1 "plugins\$p" 2>&1 | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0) { Write-Output "FAIL crypto_plugin (Windows): plugin_audit.ps1 ${p}: $($au -join ' | ')"; $fail = 1 }
}
if ($fail -eq 0) { Write-Output "crypto_plugin (Windows): ok (the default password hash takes $ms ms)" }
exit $fail
