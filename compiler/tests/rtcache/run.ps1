# Written on Linux; untested on Windows until the first run. Runtime cache key (pre-freeze, Dec 2026): the checks of run.sh for hua.ps1.
# 1. Static: every `#include "..."` of compiler\runtime\hua_rt.c / hua_rt.h is named in the runtime key list of hua.ps1 and the KEY= line of hua.sh.
# 2. Behaviour, in an isolated copy (hua.ps1, tools\, compiler\runtime\, bin\hua.exe in the repo layout; hua.ps1 finds bin\hua.exe, the runtime
#    and tools\ from its own folder, $MyInvocation.MyCommand.Path): hua_case_table.h is compiled in only with -DHUA_CASE_TABLE, so the copy builds
#    through a HUA_CC wrapper (case-cc.cmd) around a gcc-style compiler (gcc or clang on PATH, else the bundled zig cc); with none the behaviour
#    part says SKIP. The program prints the code points of "\u00e9".upper (e-acute) ([201] = E-acute; ASCII, so no console encoding question); then the
#    {233,233,201}, row of the case table becomes {233,233,233}, and the next run must print [233] from a second folder under build\rt.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$fail = 0
function Bad($m) { Write-Host "FAIL rtcache (Windows): $m"; $script:fail = 1 }
# 1. static
$rt = Join-Path $Root "compiler\runtime"
$shKey = @(Get-Content -LiteralPath (Join-Path $Root "hua.sh") | Where-Object { $_.StartsWith('KEY=$(cat ') }) -join "`n"
$psKey = @(Get-Content -LiteralPath (Join-Path $Root "hua.ps1") | Where-Object { $_.Contains('foreach ($n in "hua_rt.c"') }) -join "`n"
if (-not $shKey) { Bad "no KEY= line in hua.sh" }
if (-not $psKey) { Bad "no runtime key foreach line in hua.ps1" }
$inc = @()
foreach ($f in "hua_rt.c", "hua_rt.h") {
    foreach ($l in Get-Content -LiteralPath (Join-Path $rt $f)) { if ($l -match '^\s*#\s*include\s*"([^"]+)"') { $inc += $Matches[1] } }
}
foreach ($n in ($inc | Sort-Object -Unique)) {
    if (-not $shKey.Contains("`"`$RT/$n`"")) { Bad "hua.sh runtime key does not hash $n" }
    if (-not $psKey.Contains("`"$n`"")) { Bad "hua.ps1 runtime key does not hash $n" }
}
# 2. behaviour
$hexe = Join-Path $Root "bin\hua.exe"
if (-not (Test-Path -LiteralPath $hexe)) { Bad "bin\hua.exe missing (run bootstrap.cmd first)"; exit 1 }
$cc = $null; $pre = ""
foreach ($c in "gcc", "clang") { $g = Get-Command $c -ErrorAction SilentlyContinue; if ($g) { $cc = $g.Source; break } }
if (-not $cc) {
    . (Join-Path $Root "tools\toolchain.lib.ps1")
    $z = Get-HuaTcZig
    if ($z) { $cc = $z; $pre = " cc" }
}
$T = Join-Path ([System.IO.Path]::GetTempPath()) ("rtcache." + [guid]::NewGuid().ToString("N"))
try {
    if (-not $cc) { Write-Host "SKIP rtcache (Windows) behaviour: no gcc, clang or bundled zig cc (hua.cmd toolchain); the static check ran" }
    else {
        $C = Join-Path $T "copy"
        New-Item -ItemType Directory -Force -Path (Join-Path $C "compiler"), (Join-Path $C "bin") | Out-Null
        Copy-Item -LiteralPath (Join-Path $Root "hua.ps1") -Destination $C
        Copy-Item -LiteralPath (Join-Path $Root "tools") -Destination (Join-Path $C "tools") -Recurse
        Copy-Item -LiteralPath $rt -Destination (Join-Path $C "compiler\runtime") -Recurse
        Copy-Item -LiteralPath $hexe -Destination (Join-Path $C "bin\hua.exe")
        $W = Join-Path $T "case-cc.cmd"
        [System.IO.File]::WriteAllText($W, "@`"$cc`"$pre -DHUA_CASE_TABLE %*`r`n", (New-Object System.Text.UTF8Encoding $false))
        $env:HUA_CC = $W
        $src = Join-Path $T "up.hua"
        $text = "rule main(sys)`n    sys.print(Text(`"" + [char]0xE9 + "`".upper.codes))`nend`n"
        [System.IO.File]::WriteAllText($src, $text, (New-Object System.Text.UTF8Encoding $false))   # UTF-8 without BOM
        $hps = Join-Path $C "hua.ps1"
        $o1 = (@(& powershell -NoProfile -ExecutionPolicy Bypass -File $hps run $src 2>&1 | ForEach-Object { "$_" }) -join "|").Trim(); $r1 = $LASTEXITCODE
        if ($r1 -ne 0 -or $o1 -ne "[201]") { Bad "first run: want [201] (E-acute), exit 0; got exit ${r1}: $o1" }
        $rtc = Join-Path $C "build\rt"
        $n1 = @(Get-ChildItem -LiteralPath $rtc -ErrorAction SilentlyContinue).Count
        if ($n1 -ne 1) { Bad "first run: want 1 folder under build\rt, got $n1" }
        $tb = Join-Path $C "compiler\runtime\hua_case_table.h"
        $old = Get-Content -LiteralPath $tb -Raw
        $new = $old -replace '\{233,233,201\},', '{233,233,233},'
        if ($new -ceq $old) { Bad "the replace changed nothing in hua_case_table.h (the {233,233,201}, row is gone?)"; exit 1 }
        [System.IO.File]::WriteAllText($tb, $new, (New-Object System.Text.UTF8Encoding $false))
        $o2 = (@(& powershell -NoProfile -ExecutionPolicy Bypass -File $hps run $src 2>&1 | ForEach-Object { "$_" }) -join "|").Trim(); $r2 = $LASTEXITCODE
        if ($r2 -ne 0 -or $o2 -ne "[233]") { Bad "after the case-table change: want [233] (e-acute, a rebuilt runtime), exit 0; got exit ${r2}: $o2" }
        $n2 = @(Get-ChildItem -LiteralPath $rtc -ErrorAction SilentlyContinue).Count
        if ($n2 -ne 2) { Bad "after the case-table change: want 2 folders under build\rt, got $n2" }
    }
} finally {
    Remove-Item Env:HUA_CC -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $T -Recurse -Force -ErrorAction SilentlyContinue
}
if ($fail -eq 0) { Write-Host "PASS rtcache (Windows)" } else { exit 1 }
