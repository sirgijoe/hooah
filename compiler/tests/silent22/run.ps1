# Group 22 (Dec 2026): the checks of run.sh for hua.ps1 / bin\hua.exe. Written on Linux; first Windows run PASS Dec 20 2026 (tools\run_winsuites.ps1).
# Each reject fixture gives exactly ONE error line holding the text; quiet fixtures check with no warning; `hua rename` caps its file list.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$Hua = Join-Path $Root "hua.ps1"
$D = Join-Path $Root "compiler\tests\silent22"
$T = Join-Path ([System.IO.Path]::GetTempPath()) ("silent22." + [guid]::NewGuid().ToString("N")); New-Item -ItemType Directory -Force -Path $T | Out-Null
$fail = 0
function Bad($m) { Write-Host "FAIL silent22 (Windows): $m"; $script:fail = 1 }
function Hua { $script:out = @(& powershell -NoProfile -ExecutionPolicy Bypass -File $Hua @args 2>&1 | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE }
function Rej($f, $text) {
    Hua check (Join-Path $D $f)
    $errs = @($script:out | Where-Object { $_ -match ': line [0-9]+: ' })
    if ($script:rc -eq 0 -or $errs.Count -ne 1 -or -not ($script:out -join "`n").Contains($text)) { Bad "$f (rc $($script:rc), want one error with $text): $($script:out -join ' | ')" }
}
function Quiet($f) {
    Hua check (Join-Path $D $f)
    if ($script:rc -ne 0 -or ($script:out -join "`n").Contains("warning")) { Bad "$f should check quietly (rc $($script:rc)): $($script:out -join ' | ')" }
}
try {
    Rej "print_recv_text.hua" '`Text` has no method `.print(..)`; write `sys.print(x)` inside `rule main(sys)`'
    Rej "print_recv_int.hua" '`Int` has no method `.warn(..)`; write `sys.warn(x)`'
    Quiet "print_ok.hua"
    Rej "fail_dropped.hua" 'line 5: `Fail(..)` alone on this line is dropped and the rule goes on; write `return Fail(..)`'
    Rej "fail_dropped_loop.hua" 'line 6: `Pass(..)` alone on this line is dropped'
    Rej "hold_dropped.hua" 'line 6: `Hold(..)` alone on this line is dropped'
    Quiet "result_tail_ok.hua"
    Hua check (Join-Path $D "bare_values.hua")
    $w = @($script:out | Where-Object { $_.Contains(": warning: ") })
    if ($script:rc -ne 0 -or $w.Count -ne 5 -or -not ($script:out -join "`n").Contains('line 24: warning: the result of `total(..)` is discarded here')) { Bad "S3 bare_values (rc $($script:rc)): $($script:out -join ' | ')" }
    Quiet "bare_values_ok.hua"
    Rej "list_type_literal.hua" 'the brackets of `[T]()` / `{K: V}()` need a type, not a value'
    Rej "map_type_literal.hua" 'the brackets of `[T]()` / `{K: V}()` need a type, not a value'
    Rej "list_type_module.hua" '`zzz` in this type is not a module this file uses'
    Quiet "list_type_ok.hua"
    Rej "extra_end_header.hua" 'line 6: `else` with no open `if`: the `end` on line 4 already closed the `if` from line 4; remove the extra `end`'
    Rej "extra_end_line.hua" 'line 7: `else` with no open `if`: the `end` on line 6 already closed the `if` from line 4'
    Rej "while_lost_end.hua" 'line 7: `else` inside the `while` from line 5; that block needs its `end` before this line'
    Rej "lost_end_example.hua" 'line 3: expected `end` for `rule clamp` before line 11, where the next `>>` example starts; add `end` there'
    Rej "extra_end_rule.hua" 'line 9: unexpected `n` outside any rule: `rule clamp` (line 4) was closed by the `end` on line 8; an extra `end` between them closed it early'
    Rej "unfinished_value.hua" 'line 5: the value on this line is not finished; close its `(` or `[`, or write the value'
    Quiet "bracket_lines_ok.hua"
    $rn = Join-Path $T "rn"; New-Item -ItemType Directory -Force -Path $rn | Out-Null
    $utf8 = New-Object System.Text.UTF8Encoding($false)
    [System.IO.File]::WriteAllText((Join-Path $rn "util.hua"), ">> helper(2) == 3`nrule helper(n Int) Int`n    n + 1`nend`n", $utf8)
    foreach ($i in 1..7) { [System.IO.File]::WriteAllText((Join-Path $rn "a$i.hua"), "use util`n`n>> f$i(1) == 2`nrule f$i(n Int) Int`n    util.helper(n)`nend`n", $utf8) }
    Hua rename (Join-Path $rn "util.hua") helper bump
    if ($script:rc -ne 0 -or -not (($script:out -join "`n") -match 'renamed helper -> bump: 9 lines in 8 files \(util\.hua, (a[0-9]\.hua, ){4}\+3 more\)')) { Bad "S6 rename list (rc $($script:rc)): $($script:out -join ' | ')" }
} finally {
    Remove-Item -Recurse -Force $T -ErrorAction SilentlyContinue
}
if ($fail -eq 0) { Write-Host "PASS silent22 (Windows)" } else { exit 1 }
