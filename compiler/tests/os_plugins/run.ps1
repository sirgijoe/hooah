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

# tar: archives of the tar.exe of Windows are taken apart, and it takes apart ours. It cannot write or read a name outside the code page
# (it crashes on one), so that file is left out here; run.sh has it.
Build-One "tar_real"
$SysTar = Join-Path $env:SystemRoot "System32\tar.exe"
if (Test-Path -LiteralPath $SysTar) {
    New-Item -ItemType Directory -Force "$T\tar\o1", "$T\tar\o2" | Out-Null
    Push-Location -LiteralPath "$T\tar"
    $Exe = "$T\tar_real.exe"
    & $Exe tree src | Out-Null
    Get-ChildItem -LiteralPath src -File | Where-Object { $_.Name -match '[^ -~]' } | Remove-Item
    & $Exe pack src ours.tar | Out-Null; & $Exe pack src ours.tar.gz | Out-Null
    & $SysTar -xf ours.tar -C o1; & $SysTar -xzf ours.tar.gz -C o2
    & $SysTar --format=pax -cf pax.tar -C src . ; & $SysTar --format=gnutar -czf gnu.tar.gz -C src .
    & $Exe extract pax.tar x1 | Out-Null; & $Exe extract gnu.tar.gz x2 | Out-Null
    foreach ($dir in @("o1", "o2", "x1", "x2")) { $r = "$(& $Exe same src $dir)"; if ($r -cne "same, 8 names") { Write-Bad "tar ${dir}: $r" } }
    Pop-Location
} else { Write-Output "note os_plugins: no tar.exe here; the comparison is skipped" }

# sysinfo: against what Windows says; the free memory and disk only for sense (they move)
Build-One "sysinfo_real"
$o = @(& "$T\sysinfo_real.exe" hua.cmd 2>&1 | ForEach-Object { "$_" })
$cv = Get-ItemProperty "HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion"
$want = @("os=windows", "sys_os=windows", "cpus=$([Environment]::ProcessorCount)", "host=$([Net.Dns]::GetHostName())", "odd=", "file=read",
    "missing=there is no ``no such folder/x``", "inside=read", "outside=no access to ``..``",
    "disk=$((New-Object IO.DriveInfo ([IO.Path]::GetPathRoot($Root))).TotalSize)")
foreach ($l in $want) { if ($o -cnotcontains $l) { Write-Bad "sysinfo_real: expected $l in: $($o -join ' | ')" } }
$cores = (Get-CimInstance Win32_Processor | Measure-Object -Property NumberOfCores -Sum).Sum
if ($o -cnotcontains "cores=$cores") { Write-Bad "sysinfo_real: expected cores=$cores in: $($o -join ' | ')" }
# the registry of the display drivers names each real card and, in most drivers, its memory
$cards = @(Get-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\0*" -ErrorAction SilentlyContinue)
foreach ($g in @($o -match "^gpu=")) {
    $name = $g.Substring(4, $g.LastIndexOf(": ") - 4); $mem = [int64]$g.Substring($g.LastIndexOf(": ") + 2)
    $reg = @($cards | Where-Object { $_.DriverDesc -ceq $name })
    if ($reg.Count -eq 0) { Write-Bad "sysinfo_real: no display driver is named $name" }
    elseif ($reg[0]."HardwareInformation.qwMemorySize" -and ($mem -le 0 -or $mem -gt $reg[0]."HardwareInformation.qwMemorySize")) { Write-Bad "sysinfo_real: memory of ${g}" }
}
if (-not ($o -match "^gpus=[0-9]+$")) { Write-Bad "sysinfo_real: the graphics cards are not known: $($o -join ' | ')" }
if (-not ($o -match "^version=.*\(build $($cv.CurrentBuildNumber)\)$")) { Write-Bad "sysinfo_real: version in: $($o -join ' | ')" }

# notify: built only; a run would put a message on the screen (notify_real.hua says how to do that by hand)
Build-One "notify_real"

# serial: built only (no port to talk to; run.sh has the tests on a pseudo-terminal), and the list of the ports of this computer
Build-One "serial_real"
$o = @(& "$T\serial_real.exe" list - 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0) { Write-Bad "serial_real list: $($o -join ' | ')" }

foreach ($p in @("dns", "watch", "tar", "sysinfo", "notify", "serial")) {
    $u = @(& .\hua.cmd test plugins\$p\tests\all.hua 2>&1 | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0) { Write-Bad "$p unit tests: $($u -join ' | ')" }
    if (-not (Test-Path -LiteralPath "plugins\$p\native")) { continue }
    $au = @(& powershell -NoProfile -ExecutionPolicy Bypass -File tools\plugin_audit.ps1 plugins\$p 2>&1 | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0) { Write-Bad "plugin_audit.ps1 ${p}: $($au -join ' | ')" }
}
Remove-Item -Recurse -Force -LiteralPath $T -ErrorAction SilentlyContinue
if ($script:fail -eq 0) { Write-Output "os_plugins (Windows): ok" }
exit $script:fail
