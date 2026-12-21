# Written on Linux; UNTESTED-WIN until the first run. `hua patch --strict`: the checks of run.sh for hua.ps1 (nothing with a warning passes).
# hua is run as `cmd /c "hua.cmd ... >out 2>err"` from the fixture folder, so stdout and stderr are read apart. The fixtures are written here.
# hua.ps1 hands bin\hua.exe the absolute path of the file, so the FAIL and untouched lines are matched with an optional folder in front.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$Hua = Join-Path $Root "hua.cmd"
$fail = 0
function Bad($m) { Write-Host "FAIL patch_strict (Windows): $m"; $script:fail = 1 }
$T = Join-Path ([System.IO.Path]::GetTempPath()) ("patch_strict." + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force -Path $T | Out-Null
$utf8 = New-Object System.Text.UTF8Encoding $false
function W($name, $text) { [System.IO.File]::WriteAllText((Join-Path $T $name), $text.Replace("`r`n", "`n"), $utf8) }
$clean = ">> (2) == 4`nrule double(n Int) Int`n    n * 2`nend`n`n>> (20) == 2`nrule tenth(n Int) Int`n    n div 10`nend`n"
W "clean.hua" $clean
W "warned.hua" ("use json`n`n" + $clean)
W "good.txt" "rule double(n Int) Int`n    n + n`nend`n"
W "newwarn.txt" "rule double(n Int) Int`n    spare = 3`n    n + n`nend`n"
W "fuzz.txt" "rule tenth(n Int) Int`n    n div 10 + 0 div n`nend`n"
W "add.txt" ">> (3) == 4`nrule inc(n Int) Int`n    n + 1`nend`n"
W "plan.json" "{`"edits`": [{`"target`": `"double`", `"body`": `"rule double(n Int) Int\n    n + n\nend\n`"}]}`n"
$calc = Join-Path $T "calc.hua"; $orig = Join-Path $T "orig.hua"
function Fresh($name) { Copy-Item -LiteralPath (Join-Path $T "$name.hua") -Destination $calc -Force; Copy-Item -LiteralPath (Join-Path $T "$name.hua") -Destination $orig -Force }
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
function Match($lines, $re) { return @($lines | Where-Object { $_ -cmatch $re }).Count }
function Rejected($name, $count, $untouched) {
    $failRe = '^FAIL: (.*[\\/])?calc\.hua checked, with ' + [regex]::Escape($count) + ' \(--strict: warnings fail\)$'
    if ($rc -ne 1 -or $e.Count -lt 1 -or $e[0] -cne "PATCH REJECTED" -or (Match $e $failRe) -ne 1 -or (Match $e $untouched) -ne 1 -or (Match ($o + $e) '^OK: ') -ne 0 -or -not (Same)) { Bad "$name (rc $rc): $all" }
}
$untouchedFile = '^(.*[\\/])?calc\.hua untouched$'
$warnJson = '^(.*[\\/])?calc\.hua: line 1: warning: `use json` is not used'
try {
    # S1 a warning already in the file + a good patch + --strict: rejected, the warning printed, the file unchanged
    Fresh "warned"; Run "calc.hua double --body-file good.txt --strict"
    Rejected "S1" "1 warning" $untouchedFile
    if ((Match $e $warnJson) -ne 1) { Bad "S1 warning line missing: $all" }
    # S2 a clean file + a patch that adds a warning (a local never read) + --strict: rejected
    Fresh "clean"; Run "calc.hua double --body-file newwarn.txt --strict"
    Rejected "S2" "1 warning" $untouchedFile
    if ((Match $e '^(.*[\\/])?calc\.hua: line 3: .*`spare`') -ne 1) { Bad "S2 warning line missing: $all" }
    # S3 both warnings printed and counted
    Fresh "warned"; Run "calc.hua double --body-file newwarn.txt --strict"
    Rejected "S3" "2 warnings" $untouchedFile
    if ((Match $e '^(.*[\\/])?calc\.hua: line [0-9]+: ') -ne 2) { Bad "S3 want 2 warning lines: $all" }
    # S4 a clean file + a clean patch + --strict: patched, exit 0
    Fresh "clean"; Run "calc.hua double --body-file good.txt --strict"
    if ($rc -ne 0 -or (Match $o '^OK: patched double in (.*[\\/])?calc\.hua \(lines 2\.\.4\)$') -ne 1 -or $all.Contains("REJECTED") -or $all.Contains("warning") -or -not ([System.IO.File]::ReadAllText($calc).Contains("    n + n"))) { Bad "S4 clean strict patch (rc $rc): $all" }
    # S5 no --strict: as before (exit 0, no warning printed, no rejection)
    Fresh "warned"; Run "calc.hua double --body-file good.txt"
    if ($rc -ne 0 -or (Match $o '^OK: patched double in (.*[\\/])?calc\.hua \(lines 4\.\.6\)$') -ne 1 -or $all.Contains("REJECTED") -or $all.Contains("warning") -or $all.Contains("--strict")) { Bad "S5 no strict (rc $rc): $all" }
    Fresh "clean"; Run "calc.hua double --body-file newwarn.txt"
    if ($rc -ne 0 -or (Match $o '^OK: patched double') -ne 1 -or $all.Contains("REJECTED") -or $all.Contains("--strict")) { Bad "S5b no strict, new warning (rc $rc): $all" }
    # S6 --strict still turns a fuzz fault into a FAIL; without it the fault stays WARN
    Fresh "clean"; Run "calc.hua tenth --body-file fuzz.txt --strict"
    if ($rc -ne 1 -or (Match $o '^FAIL fuzz tenth\(0\): ') -ne 1 -or $all.Contains("checked, with") -or -not (Same)) { Bad "S6 strict fuzz fault (rc $rc): $all" }
    Fresh "clean"; Run "calc.hua tenth --body-file fuzz.txt"
    if ($rc -ne 0 -or (Match $o '^WARN fuzz tenth\(0\): ') -ne 1) { Bad "S6b fuzz fault without strict stays WARN (rc $rc): $all" }
    # S7 the other forms: --stdin, --line, --add, --no-test, --batch
    Fresh "warned"; Run "calc.hua double --stdin --strict <good.txt"
    Rejected "S7 --stdin" "1 warning" $untouchedFile
    Fresh "warned"; Run "calc.hua double --line `"n * 2`" `"n + n`" --strict"
    Rejected "S7 --line" "1 warning" $untouchedFile
    Fresh "warned"; Run "calc.hua inc --body-file add.txt --add --strict"
    Rejected "S7 --add" "1 warning" $untouchedFile
    Fresh "warned"; Run "calc.hua double --body-file good.txt --no-test --strict"
    Rejected "S7 --no-test" "1 warning" $untouchedFile
    Fresh "warned"; Run "--batch plan.json calc.hua --strict"
    Rejected "S7 --batch" "1 warning" '^no files changed$'
    Fresh "clean"; Run "calc.hua inc --body-file add.txt --add --strict"
    if ($rc -ne 0 -or (Match $o '^OK: patched inc') -ne 1) { Bad "S7 clean --add --strict (rc $rc): $all" }
    Fresh "clean"; Run "--batch plan.json calc.hua --strict"
    if ($rc -ne 0 -or (Match $o '^OK: patched batch \(1 edit') -ne 1) { Bad "S7 clean --batch --strict (rc $rc): $all" }
} finally {
    Remove-Item -LiteralPath $T -Recurse -Force -ErrorAction SilentlyContinue
}
if ($fail -eq 0) { Write-Host "PASS patch_strict (Windows)" }
exit $fail
