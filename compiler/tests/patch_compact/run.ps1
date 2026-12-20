# Written on Linux; untested on Windows until the first run. Compact `hua patch` output (pre-freeze, Dec 2026): the checks of run.sh for hua.ps1.
# hua is run as `cmd /c "hua.cmd ... >out 2>err"` from the fixture folder, so stdout and stderr are read apart. The fixtures are written here.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$Hua = Join-Path $Root "hua.cmd"
$fail = 0
function Bad($m) { Write-Host "FAIL patch_compact (Windows): $m"; $script:fail = 1 }
$T = Join-Path ([System.IO.Path]::GetTempPath()) ("patch_compact." + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force -Path $T | Out-Null
$utf8 = New-Object System.Text.UTF8Encoding $false
function W($name, $text) { [System.IO.File]::WriteAllText((Join-Path $T $name), $text.Replace("`r`n", "`n"), $utf8) }
W "orig.hua" ">> (2) == 4`n>> (5) == 10`nrule double(n Int) Int`n    n * 2`nend`n`n>> (3) == 4`nrule inc(n Int) Int`n    n + 1`nend`n`n>> (20) == 2`nrule tenth(n Int) Int`n    n div 10`nend`n"
W "good.txt" "rule double(n Int) Int`n    n + n`nend`n"
W "bad.txt" "rule double(n Int) Int`n    n * 3`nend`n"
W "warn.txt" "rule tenth(n Int) Int`n    n div 10 + 0 div n`nend`n"
W "warnbad.txt" "rule tenth(n Int) Int`n    20 div n`nend`n"
$calc = Join-Path $T "calc.hua"; $orig = Join-Path $T "orig.hua"
function Fresh { Copy-Item -LiteralPath $orig -Destination $calc -Force }
function Same { return ([System.IO.File]::ReadAllText($orig) -ceq [System.IO.File]::ReadAllText($calc)) }
function Run([string]$argline) {
    $of = Join-Path $T "o.txt"; $ef = Join-Path $T "e.txt"
    Push-Location -LiteralPath $T
    & cmd /c "`"$Hua`" patch $argline >`"$of`" 2>`"$ef`""
    $script:rc = $LASTEXITCODE
    Pop-Location
    $script:o = @(Get-Content -LiteralPath $of | ForEach-Object { "$_" })
    $script:e = @(Get-Content -LiteralPath $ef | ForEach-Object { "$_" })
    $script:all = ($script:o + $script:e) -join " | "
}
function Has($lines, $exact) { return @($lines | Where-Object { $_ -ceq $exact }).Count -gt 0 }
function Count($lines, $prefix) { return @($lines | Where-Object { $_.StartsWith($prefix) }).Count }
try {
    # P1 a passing patch: no PASS line, one summary line, fuzz, diff and OK lines, the file changed
    Fresh; Run "calc.hua double --body-file good.txt"
    if ($rc -ne 0 -or (Count ($o + $e) "PASS ") -ne 0 -or (Count $o "4 examples: ") -ne 1 -or -not (Has $o "4 examples: 4 passed, 0 failed") -or (Count $o "fuzz: ") -ne 1 -or (Count $o "diff double: no change") -ne 1 -or -not (@($o | Where-Object { $_ -match '^OK: patched double in (.*[\\/])?calc\.hua \(lines 3\.\.5\)$' }).Count) -or $all.Contains("PATCH REJECTED")) { Bad "P1 (rc $rc): $all" }
    if (-not ([System.IO.File]::ReadAllText($calc).Contains("    n + n"))) { Bad "P1 file not patched" }
    # P2 --verbose (after and before the file name): the PASS lines come back
    Fresh; Run "calc.hua double --body-file good.txt --verbose"
    if ($rc -ne 0 -or (Count $o "PASS calc.hua: ") -ne 4 -or -not (Has $o "4 examples: 4 passed, 0 failed")) { Bad "P2 --verbose (rc $rc): $all" }
    Fresh; Run "--verbose calc.hua double --body-file good.txt"
    if ($rc -ne 0 -or (Count $o "PASS calc.hua: ") -ne 4) { Bad "P2 --verbose first (rc $rc): $all" }
    # P3 rejected: PATCH REJECTED first, counts, each FAIL with its call, diff lines, untouched on stderr, exit 1, file unchanged
    Fresh; Run "calc.hua double --body-file bad.txt"
    if ($rc -ne 1) { Bad "P3 rc $rc (want 1): $all" }
    if ($o.Count -lt 1 -or $o[0] -cne "PATCH REJECTED") { Bad "P3 first line is not PATCH REJECTED: $all" }
    if (-not (Has $o "4 examples: 2 passed, 2 failed")) { Bad "P3 counts missing: $all" }
    if (-not (Has $o "FAIL calc.hua: double line 1: got 6, expected 4") -or -not (Has $o "  calc.hua:1: >> double(2) == 4")) { Bad "P3 first failure or its call missing: $all" }
    if (-not (Has $o "FAIL calc.hua: double line 2: got 15, expected 10") -or -not (Has $o "  calc.hua:2: >> double(5) == 10")) { Bad "P3 second failure or its call missing: $all" }
    if ((Count ($o + $e) "PASS ") -ne 0) { Bad "P3 PASS lines printed: $all" }
    if ((Count $o "diff double: 10 of 11 sampled inputs now give a different result") -ne 1 -or (Count $o "  changed double(2): 4 -> 6") -ne 1) { Bad "P3 diff lines missing: $all" }
    if (-not (Has $e "patch tests/fuzz failed; calc.hua untouched")) { Bad "P3 untouched line missing from stderr: $all" }
    if (-not (Same)) { Bad "P3 the file changed" }
    # P4 rejected with --verbose: the full old output
    Fresh; Run "calc.hua double --body-file bad.txt --verbose"
    if ($rc -ne 1 -or -not (Has $o "PASS calc.hua: inc line 7") -or -not (Has $o "FAIL calc.hua: double line 1: got 6, expected 4") -or $all.Contains("PATCH REJECTED") -or $all.Contains(" >> ") -or -not (Has $e "patch tests/fuzz failed; calc.hua untouched") -or -not (Same)) { Bad "P4 --verbose rejection (rc $rc): $all" }
    # P5 fuzz warnings stay; P5b a rejected patch keeps its WARN line and the call
    Fresh; Run "calc.hua tenth --body-file warn.txt"
    if ($rc -ne 0 -or (Count $o "WARN fuzz tenth(") -lt 1 -or -not (@($o | Where-Object { $_ -match '^fuzz: \d+ cases, 0 failed, [1-9]\d* warnings$' }).Count) -or (Count ($o + $e) "PASS ") -ne 0) { Bad "P5 fuzz warnings (rc $rc): $all" }
    Fresh; Run "calc.hua tenth --body-file warnbad.txt"
    if ($rc -ne 1 -or $o[0] -cne "PATCH REJECTED" -or -not (Has $o "  calc.hua:12: >> tenth(20) == 2") -or (Count $o "WARN fuzz tenth(0): ") -ne 1 -or (Count $o "diff tenth: ") -ne 1 -or -not (Same)) { Bad "P5b rejected with a warning (rc $rc): $all" }
    # P6 --verbose with --no-test is taken out too; P7 -v stays a usage error
    Fresh; Run "calc.hua double --body-file good.txt --no-test --verbose"
    if ($rc -ne 0 -or -not ([System.IO.File]::ReadAllText($calc).Contains("    n + n"))) { Bad "P6 --no-test --verbose (rc $rc): $all" }
    Fresh; Run "calc.hua double --body-file good.txt -v"
    if ($rc -ne 2 -or -not (Same)) { Bad "P7 -v should stay a usage error (rc $rc): $all" }
} finally {
    Remove-Item -LiteralPath $T -Recurse -Force -ErrorAction SilentlyContinue
}
if ($fail -eq 0) { Write-Host "PASS patch_compact (Windows)" } else { exit 1 }
