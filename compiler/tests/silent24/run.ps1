# Group 24 (Dec 2026): the checks of run.sh for hua.ps1 / bin\hua.exe. Written on Linux; first Windows run PASS Dec 20 2026 (tools\run_winsuites.ps1).
# Reject fixtures give exactly ONE error line holding the text; quiet fixtures check with no warning; `hua check --strict` fails on a warning (exit 1).
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$Hua = Join-Path $Root "hua.ps1"
$D = Join-Path $Root "compiler\tests\silent24"
$fail = 0
function Bad($m) { Write-Host "FAIL silent24 (Windows): $m"; $script:fail = 1 }
function Hua { $script:out = @(& powershell -NoProfile -ExecutionPolicy Bypass -File $Hua @args 2>&1 | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE }
function Rej($f, $text) {
    Hua check (Join-Path $D $f)
    $errs = @($script:out | Where-Object { $_ -match ': line [0-9]+: ' })
    if ($script:rc -eq 0 -or $errs.Count -ne 1 -or -not ($script:out -join "`n").Contains($text)) { Bad "$f (rc $($script:rc), want one error with $text): $($script:out -join ' | ')" }
}
function Quiet($f) {
    Hua check (Join-Path $D $f)
    if ($script:rc -ne 0 -or ($script:out -join "`n").Contains("warning") -or -not ($script:out -join "`n").Contains("checked cleanly")) { Bad "$f should check quietly (rc $($script:rc)): $($script:out -join ' | ')" }
    Hua test (Join-Path $D $f)
    if ($script:rc -ne 0) { Bad "$f test (rc $($script:rc)): $($script:out -join ' | ')" }
}
function Ck($want, $text) {   # after `Hua check ...`: exit code and a line holding the OK/FAIL text
    if ($script:rc -ne $want -or -not ($script:out -join "`n").Contains($text)) { Bad "check (rc $($script:rc), want $want and: $text): $($script:out -join ' | ')" }
}
# S1 D4
$w2 = Join-Path $D "warn_two.hua"; $ok = Join-Path $D "strict_ok.hua"; $w7 = Join-Path $D "warn_seven.hua"
Hua check $w2; Ck 0 "checked, with 2 warnings"
if (($script:out -join "`n").Contains("cleanly")) { Bad "warn_two: says cleanly: $($script:out -join ' | ')" }
Hua check $w2 --strict; Ck 1 "checked, with 2 warnings (--strict: warnings fail)"
Hua check --strict $w2; Ck 1 "checked, with 2 warnings (--strict: warnings fail)"
Hua check --strict $ok; Ck 0 "checked cleanly"
Hua check $w7; Ck 0 "checked, with 7 warnings"
if (-not ($script:out -contains "(+2 more warnings)")) { Bad "warn_seven: no (+2 more warnings): $($script:out -join ' | ')" }
Hua check $ok --strct; Ck 2 'unknown flag `--strct`'
Hua test $ok --strict; Ck 2 'hua test: unknown flag `--strict`'
foreach ($f in @("warn_two.hua", "warn_seven.hua", "strict_ok.hua")) { Hua test (Join-Path $D $f); if ($script:rc -ne 0) { Bad "$f test (rc $($script:rc)): $($script:out -join ' | ')" } }
# S2-S4 D6 (audit F11-F13)
Rej "header_if.hua" 'line 4: the `if` line ends after its condition; put `return` and the rest of the body on the next line'
Rej "header_else_if.hua" 'line 6: the `else if` line ends after its condition; put `return` and the rest of the body on the next line'
Rej "header_else.hua" 'line 7: the `else` line ends after `else`; put `t` and the rest of the body on the next line'
Rej "header_while.hua" 'line 5: the `while` line ends after its condition; put `x` and the rest of the body on the next line'
Rej "header_each.hua" 'line 5: the `each` line ends after what it walks; put `s` and the rest of the body on the next line'
Rej "header_rule.hua" 'line 3: the `rule g24_ident` line ends after its header; put `x` and the rest of the body on the next line'
Rej "arm_two_stmts.hua" 'line 7: one statement per line; put `y` on a new line'
Rej "arm_one_line.hua" 'line 6: one statement per line; put `y` on a new line'
Rej "two_fields.hua" 'line 3: one field per line in `data Person`; put `age` on the next line'
Rej "two_variants.hua" 'line 3: one variant per line in `choice Light`; put `Green` on the next line'
Rej "variant_paren.hua" 'line 4: expected `)` to close the fields of variant `Blocked`'
Rej "two_consts.hua" 'line 2: one constant per line; put `MAX` on the next line'
Rej "data_header.hua" 'line 2: the `data Person` line ends after the name; put `name` on the next line'
Quiet "lines_ok.hua"
# S5 audit F24
Rej "variant_empty_parens.hua" 'line 11: `Bad()` names none of the 1 value(s) of `Bad`; write `Bad` (no parentheses) to match it whatever it holds, or name its values: `Bad(_)`'
Quiet "variant_parens_ok.hua"
if ($fail -eq 0) { Write-Host "PASS silent24 (Windows)" } else { exit 1 }
