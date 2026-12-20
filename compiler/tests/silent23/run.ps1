# Group 23 (Dec 2026): the checks of run.sh for hua.ps1 / bin\hua.exe. Written on Linux; first Windows run PASS Dec 20 2026 (tools\run_winsuites.ps1).
# Reject fixtures give exactly ONE error line holding the text; quiet fixtures check with no warning; `hua test` with no examples notes it on stderr.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$Hua = Join-Path $Root "hua.ps1"
$D = Join-Path $Root "compiler\tests\silent23"
$fail = 0
function Bad($m) { Write-Host "FAIL silent23 (Windows): $m"; $script:fail = 1 }
function Hua { $script:out = @(& powershell -NoProfile -ExecutionPolicy Bypass -File $Hua @args 2>&1 | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE }
function Rej($f, $text) {
    Hua check (Join-Path $D $f)
    $errs = @($script:out | Where-Object { $_ -match ': line [0-9]+: ' })
    if ($script:rc -eq 0 -or $errs.Count -ne 1 -or -not ($script:out -join "`n").Contains($text)) { Bad "$f (rc $($script:rc), want one error with $text): $($script:out -join ' | ')" }
}
function Quiet($f) {
    Hua check (Join-Path $D $f)
    if ($script:rc -ne 0 -or ($script:out -join "`n").Contains("warning")) { Bad "$f should check quietly (rc $($script:rc)): $($script:out -join ' | ')" }
    Hua test (Join-Path $D $f)
    if ($script:rc -ne 0) { Bad "$f test (rc $($script:rc)): $($script:out -join ' | ')" }
}
function Warns($f, $n, [string[]]$texts) {
    Hua check (Join-Path $D $f)
    $w = @($script:out | Where-Object { $_.Contains(": warning: ") })
    if ($script:rc -ne 0 -or $w.Count -ne $n) { Bad "$f (rc $($script:rc), want $n warnings): $($script:out -join ' | ')"; return }
    foreach ($t in $texts) { if (-not ($script:out -join "`n").Contains($t)) { Bad "$f lacks: $t" } }
    Hua test (Join-Path $D $f)
    if ($script:rc -ne 0) { Bad "$f test (rc $($script:rc)): $($script:out -join ' | ')" }
}
Rej "dup_use.hua" 'line 3: `use json` is already on line 2; remove this line'
Rej "dup_map_key.hua" 'line 3: `"tea"` is in this map twice; the later value replaces the earlier one, so keep one'
Rej "dup_map_key_int.hua" '`10` is in this map twice'
Quiet "map_keys_ok.hua"
Warns "unreachable.hua" 4 @('line 7: warning: this line never runs: the `return` on line 6 leaves the block first', 'line 20: warning: this line never runs: the `break` on line 19', 'line 23: warning: this line never runs: the `continue` on line 22', 'line 31: warning: this line never runs: the `return` on line 30')
Quiet "reachable_ok.hua"
Warns "unused_use.hua" 1 @('line 3: warning: `use csv` is not used: nothing in this file names `csv`; remove the line')
Quiet "used_use_ok.hua"
# S5: stdout and stderr apart: the note must be on stderr only, and the exit code 1
$so = @(& powershell -NoProfile -ExecutionPolicy Bypass -File $Hua test (Join-Path $D "zero_examples.hua") 2>$null | ForEach-Object { "$_" }); $src = $LASTEXITCODE
Hua test (Join-Path $D "zero_examples.hua")
if ($src -ne 0 -or ($so -join "`n").Contains("checked nothing") -or -not ($script:out -join "`n").Contains("checked nothing here")) { Bad "S5 zero_examples (rc $src): stdout $($so -join ' | ') all $($script:out -join ' | ')" }
Warns "else_if_same.hua" 1 @('line 9: warning: this `else if` repeats the condition on line 5, so its branch never runs')
Quiet "else_if_ok.hua"
Warns "lost_result_type.hua" 1 @('line 3: warning: rule `alive` returns Nothing (no result type in its header), so this last value is thrown away; if it is the result, write `rule alive(..) Bool`')
if ($fail -eq 0) { Write-Host "PASS silent23 (Windows)" } else { exit 1 }
