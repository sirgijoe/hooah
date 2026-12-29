# usage: powershell -File <repo>\tools\plugin_audit.ps1 <plugin folder> [-Check]
# Windows twin of tools/plugin_audit.sh (same allow-lists in tools\plugin_audit.lists).
# Compiles each native source with the Visual Studio compiler (run it in a developer prompt) and lists the symbols the object needs
# with dumpbin /symbols (the UNDEF external rows). The audit file it writes is the one the .sh writes, so a plugin audited on Linux
# and on Windows must agree; symbols that only one platform has (__imp_ names, _ prefix) are stripped before they are written.
param([Parameter(Mandatory = $true)][string]$Plugin, [switch]$Check)
$ErrorActionPreference = "Stop"
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path -LiteralPath $vswhere) {
        $vc = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($vc) {
            $bat = Join-Path $vc "VC\Auxiliary\Build\vcvars64.bat"
            if (Test-Path -LiteralPath $bat) {
                $envOut = cmd /c "call `"$bat`" >nul && set"
                foreach ($line in $envOut) {
                    if ($line -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], "Process") }
                }
            }
        }
    }
}
$Root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$P = (Resolve-Path -LiteralPath $Plugin).Path
$j = Get-Content -Raw -LiteralPath (Join-Path $P "plugin.json") | ConvertFrom-Json
$needs = @($j.needs); $srcs = @($j.native.sources); $inc = @($j.native.include); $defs = @($j.native.defines)
$allow = @{}
foreach ($line in Get-Content -LiteralPath (Join-Path $Root "tools\plugin_audit.lists")) {
    if ($line.StartsWith("#")) { continue }
    $f = $line.Split("`t"); if ($f.Count -lt 2) { continue }
    if ($f[0] -eq "base" -or ($f[0] -eq "threads" -and $j.native.threads) -or $needs -contains $f[0]) { foreach ($s in $f[1].Split(" ")) { if ($s) { $allow[$s] = 1 } } }
}
# native\AUDIT-EXTRA.txt (optional): <symbol><TAB><why>; symbols the plugin's library needs although its `needs` do not cover them (see plugin_audit.sh)
$extraFile = Join-Path $P "native\AUDIT-EXTRA.txt"
if (Test-Path -LiteralPath $extraFile) { foreach ($line in Get-Content -LiteralPath $extraFile) { if ($line.StartsWith("#")) { continue }; $f = $line.Split("`t"); if ($f.Count -ge 2 -and $f[0]) { $allow[$f[0]] = 1 } } }
$T = Join-Path ([System.IO.Path]::GetTempPath()) ("hua.audit." + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force -Path $T | Out-Null
try {
    $syms = @{}; $defd = @{}; $i = 0
    foreach ($s in $srcs) {
        $i++; $obj = Join-Path $T "o$i.obj"
        $args2 = @("/nologo", "/c", "/I", (Join-Path $Root "compiler\runtime"), "/FI", (Join-Path $Root "compiler\runtime\hua_plugin.h"))
        if ($j.native.abi -eq 2) { $args2 += "/DHP_ABI=2" }
        foreach ($d in $inc) { $args2 += @("/I", (Join-Path $P $d)) }
        foreach ($d in $defs) { $args2 += @("/D", $d) }
        & cl.exe @args2 (Join-Path $P $s) "/Fo:$obj" | Out-Null
        if ($LASTEXITCODE -ne 0) { Write-Error "plugin_audit: $s does not compile"; exit 1 }
        foreach ($l in (& dumpbin.exe /nologo /symbols $obj)) {
            # an UNDEF row with a size is not a missing name: it is an uninitialised global this source holds (a "common" symbol)
            if ($l -match "^\s*[0-9A-F]+\s+([0-9A-F]+)\s+UNDEF\b.*\bExternal\b\s+\|\s+(\S+)" -and [Convert]::ToInt64($Matches[1], 16) -ne 0) {
                $defd[($Matches[2] -replace "^__imp_", "" -replace "^_(?!_)", "")] = 1
            } elseif ($l -match "\bUNDEF\b.*\bExternal\b\s+\|\s+(\S+)") {
                $n = $Matches[1] -replace "^__imp_", "" -replace "^_(?!_)", ""
                $syms[$n] = 1
            } elseif ($l -match "\bSECT\d+\b.*\bExternal\b\s+\|\s+(\S+)") {
                $defd[($Matches[1] -replace "^__imp_", "" -replace "^_(?!_)", "")] = 1   # defined by this source: another source of the plugin may call it
            }
        }
    }
    foreach ($k in @($defd.Keys)) { $syms.Remove($k) }
    $msvcCrt = @("fltused", "dclass", "dsign", "msize", "localtime64_s", "RaiseException", "byteswap_uint64", "byteswap_ulong", "byteswap_ushort", "lrotl")   # byteswap_*, lrotl: reorder bits; calls only in the unoptimised audit build
    $bad = @($syms.Keys | Where-Object { (-not $_.StartsWith("hp_") -or ($_ -eq "hp_window" -and $needs -notcontains "ui")) -and -not $allow.ContainsKey($_) -and -not $_.StartsWith("__") -and -not $_.StartsWith("?_") -and -not ($msvcCrt -contains $_) } | Sort-Object)
    # names in the source text that only a plugin with that need may use (the rows `word:<need>`)
    foreach ($line in Get-Content -LiteralPath (Join-Path $Root "tools\plugin_audit.lists")) {
        if ($line -notmatch '^word:([a-z]+)\t(.*)$') { continue }
        $n = $Matches[1]; $names = $Matches[2].Split(" ")
        if ($needs -contains $n) { continue }
        foreach ($s in $srcs) { $src = Get-Content -Raw -LiteralPath (Join-Path $P $s); foreach ($w in $names) { if ($w -and $src -cmatch "(?<![A-Za-z0-9_])$w(?![A-Za-z0-9_])") { $bad += "$w($n)" } } }
    }
    if ($bad.Count -gt 0) { [Console]::Error.WriteLine("plugin_audit: $(Split-Path -Leaf $P) needs [$($needs -join ' ')] but its C code calls: $($bad -join ' ')"); exit 1 }
    Write-Host "plugin_audit: ok ($($syms.Count) symbols; compare with native\AUDIT.txt written on Linux, which lists the platform-independent ones)"
    exit 0
}
finally { Remove-Item -LiteralPath $T -Recurse -Force -ErrorAction SilentlyContinue }
