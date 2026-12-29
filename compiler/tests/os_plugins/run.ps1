# The plugins that reach the operating system, against the real one on Windows (the twin for Linux and macOS is run.sh), and their
# symbol audit. Unit tests on the fakes: plugins\<name>\tests\all.hua. Works only in build\os_plugins and on 127.0.0.1.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$env:HUA_PLUGIN_ROOT = Join-Path $Root "plugins"
$T = Join-Path $Root "build\os_plugins"
$D = "compiler\tests\os_plugins"
$script:fail = 0
function Write-Bad([string]$what) { Write-Output "FAIL os_plugins (Windows): $what"; $script:fail = 1 }
function Build-One([string]$name) {
    $o = @(& cmd /c "`"$Root\hua.cmd`" build $D\$name.hua -OutExe `"$T\$name.exe`" 2>&1" | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0) { Write-Bad "$name does not build: $($o -join ' | ')" }
}
# compares what a program printed (through cmd and a file, so PowerShell does not change the characters) with <name>.expected
function Compare-Output([string]$name, [string]$rest) {
    & cmd /c "`"$T\$name.exe`" $rest > `"$T\$name.txt`" 2>&1"
    $got = [IO.File]::ReadAllText("$T\$name.txt").Replace("`r`n", "`n")
    $want = [IO.File]::ReadAllText("$Root\$D\$name.expected").Replace("`r`n", "`n")
    if (-not $got.StartsWith($want)) { Write-Bad "$name printed: $($got.Replace("`n", ' | '))" }
    return
}
if (Test-Path -LiteralPath $T) { Remove-Item -Recurse -Force -LiteralPath $T }
New-Item -ItemType Directory -Force $T | Out-Null

# dns: a server on this computer (wrong, cut, forged, late and missing answers, UDP and TCP); then the servers this computer names
Build-One "dns_server"; Build-One "dns_real"
Compare-Output "dns_real" "`"$T\dns_server.exe`""
$own = Get-Content -LiteralPath "$T\dns_real.txt" | Select-Object -Last 1
if ($own -cnotmatch '^this computer: (true|this computer names no DNS server)$') { Write-Bad "the DNS servers of this computer: $own" }

# watch: a tour of every kind of change (a link that leads out of the folder is not followed), then random changes followed to the end
Build-One "watch_real"; Build-One "watch_random"
New-Item -ItemType Directory -Force "$T\base\outside", "$T\base\w" | Out-Null
New-Item -ItemType Junction -Path "$T\base\w\link" -Target "$T\base\outside" | Out-Null
Compare-Output "watch_real" "`"$T\base`""
foreach ($seed in 1..3) {
    New-Item -ItemType Directory -Force "$T\r$seed" | Out-Null
    $r = "$(& "$T\watch_random.exe" "$T\r$seed" $seed 20 2>&1)"
    if ($r -cne "ok") { Write-Bad "watch_random: $r" }
}

foreach ($p in @("dns", "watch")) {
    $u = @(& .\hua.cmd test plugins\$p\tests\all.hua 2>&1 | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0) { Write-Bad "$p unit tests: $($u -join ' | ')" }
    $au = @(& powershell -NoProfile -ExecutionPolicy Bypass -File tools\plugin_audit.ps1 plugins\$p 2>&1 | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0) { Write-Bad "plugin_audit.ps1 ${p}: $($au -join ' | ')" }
}
Remove-Item -Recurse -Force -LiteralPath $T -ErrorAction SilentlyContinue
if ($script:fail -eq 0) { Write-Output "os_plugins (Windows): ok" }
exit $script:fail
