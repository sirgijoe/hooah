# Group 26 (Dec 2026): the checks of run.sh for hua.cmd / bin\hua.exe. Written on Linux; first Windows run PASS Dec 20 2026 (tools\run_winsuites.ps1).
# hua is run as `cmd /c "hua.cmd ... 2>&1"`, as tools/run_manifest.ps1 does. Reject fixtures give exactly the error lines listed.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$Hua = Join-Path $Root "hua.cmd"
$D = Join-Path $Root "compiler\tests\silent26"
$fail = 0
function Bad($m) { Write-Host "FAIL silent26 (Windows): $m"; $script:fail = 1 }
function Hua([string]$verb, [string]$file, [string]$extra = "") { $script:out = @(& cmd /c "`"$Hua`" $verb `"$file`"$extra 2>&1" | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE }
function Rej($f, $n, [string[]]$texts) {
    Hua check (Join-Path $D $f)
    $errs = @($script:out | Where-Object { $_ -match ': line [0-9]+(:[0-9]+)?: ' })
    $all = $script:out -join "`n"
    $ok = ($script:rc -ne 0 -and $errs.Count -eq $n)
    foreach ($t in $texts) { if (-not $all.Contains($t)) { $ok = $false } }
    if (-not $ok) { Bad "$f (rc $($script:rc), want $n error line(s) with: $($texts -join ' / ')): $($script:out -join ' | ')" }
}
function Warn1($f, $text) {
    Hua check (Join-Path $D $f)
    $w = @($script:out | Where-Object { $_.Contains(': warning: ') })
    if ($script:rc -ne 0 -or $w.Count -ne 1 -or -not ($script:out -join "`n").Contains($text)) { Bad "$f (rc $($script:rc), want one warning with $text): $($script:out -join ' | ')" }
    Hua test (Join-Path $D $f)
    if ($script:rc -ne 0) { Bad "$f test (rc $($script:rc)): $($script:out -join ' | ')" }
}
function Quiet($f) {
    Hua check (Join-Path $D $f)
    if ($script:rc -ne 0 -or ($script:out -join "`n").Contains("warning") -or -not ($script:out -join "`n").Contains("checked cleanly")) { Bad "$f should check quietly (rc $($script:rc)): $($script:out -join ' | ')" }
    if (-not (Select-String -Path (Join-Path $D $f) -Pattern '^>>' -Quiet)) { return }
    Hua test (Join-Path $D $f)
    if ($script:rc -ne 0) { Bad "$f test (rc $($script:rc)): $($script:out -join ' | ')" }
}
# S1 item 1: one plain error for a stray token after a header, field or variant line
Rej "colon_if.hua" 1 @('colon_if.hua: line 3: the `if` line ends after its condition; Hooah has no `:` here; remove it')
Rej "colon_rule.hua" 1 @('colon_rule.hua: line 2: the `rule f` line ends after its header; Hooah has no `:` here; remove it')
Rej "data_commas.hua" 1 @('data_commas.hua: line 3: one field per line in `data P`, with no commas; put `age` on the next line')
Rej "choice_pipe_head.hua" 1 @('choice_pipe_head.hua: line 2: the `choice C` line ends after the name; list the variants on the lines below, one per line, with no `=` or `|`')
Rej "choice_pipe_body.hua" 1 @('choice_pipe_body.hua: line 3: one variant per line in `choice C`, with no `|`; put `B` on the next line')
Rej "arrow_rule.hua" 1 @('arrow_rule.hua: line 2: the `rule f` line ends after its header; Hooah has no `->`: write the return type right after the `)`, as in `rule f(x Int) Int`')
Rej "brace_rule.hua" 1 @('brace_rule.hua: line 2: the `rule f` line ends after its header; Hooah blocks have no `{`: remove `{` and `}` and close the block with `end`')
Rej "do_while.hua" 1 @('do_while.hua: line 3: the `while` line ends after its condition; Hooah has no `do` here; remove it')
Rej "semicolon.hua" 1 @('semicolon.hua: line 3:10: Hooah has no `;`: a statement ends at the end of its line; remove it')
# S2 item 3 and item 8
Rej "when_head.hua" 1 @('when_head.hua: line 3: the `when` line ends after the value it matches; put `1` and the arms on the next lines')
Rej "paren_missing.hua" 1 @('paren_missing.hua: line 2: expected `)` after parameters')
# S3 item 4
Quiet "slash_word_ok.hua"
Warn1 "slash_word_warn.hua" 'slash_word_warn.hua: line 4: warning: `//` starts a comment here, so `step_size` is ignored'
# S4 item 2
Warn1 "warn_dedup.hua" 'warn_dedup.hua: line 6: warning: `n + 1` is computed and discarded here'
Hua check (Join-Path $D "warn_dedup.hua")
if (-not ($script:out -join "`n").Contains("checked, with 1 warning")) { Bad "warn_dedup.hua: want 'checked, with 1 warning': $($script:out -join ' | ')" }
# S5 item 5: plain check keeps the cap of 5; --strict prints every warning (and still fails)
Hua check (Join-Path $D "strict_all.hua")
$w = @($script:out | Where-Object { $_.Contains(': warning: ') }); $all = $script:out -join "`n"
if ($script:rc -ne 0 -or $w.Count -ne 5 -or -not $all.Contains("(+2 more warnings)") -or -not $all.Contains("checked, with 7 warnings")) { Bad "strict_all.hua plain check (rc $($script:rc)): $($script:out -join ' | ')" }
Hua check (Join-Path $D "strict_all.hua") " --strict"
$w = @($script:out | Where-Object { $_.Contains(': warning: ') }); $all = $script:out -join "`n"
if ($script:rc -ne 1 -or $w.Count -ne 7 -or $all.Contains("more warnings") -or -not $all.Contains('line 10: warning: `h` is assigned but never read') -or -not $all.Contains("checked, with 7 warnings (--strict: warnings fail)")) { Bad "strict_all.hua --strict (rc $($script:rc)): $($script:out -join ' | ')" }
Hua test (Join-Path $D "strict_all.hua")
if ($script:rc -ne 0) { Bad "strict_all.hua test (rc $($script:rc)): $($script:out -join ' | ')" }
# S6 item 6
Warn1 "unused_alias.hua" 'unused_alias.hua: line 2: warning: `use u26_helper as hh` is not used: nothing in this file names `hh`; remove the line'
Quiet "u26_helper.hua"
$oldRoot = $env:HUA_PLUGIN_ROOT; $env:HUA_PLUGIN_ROOT = Join-Path $Root "compiler\tests\plugins\shipped_ok\shipped"
Hua check (Join-Path $D "unused_plugin.hua")
if ($null -eq $oldRoot) { Remove-Item Env:HUA_PLUGIN_ROOT -ErrorAction SilentlyContinue } else { $env:HUA_PLUGIN_ROOT = $oldRoot }
$w = @($script:out | Where-Object { $_.Contains(': warning: ') })
if ($script:rc -ne 0 -or $w.Count -ne 1 -or -not ($script:out -join "`n").Contains('unused_plugin.hua: line 3: warning: `use demo` is not used')) { Bad "unused_plugin.hua (rc $($script:rc)): $($script:out -join ' | ')" }
Rej "hold_paren.hua" 1 @('hold_paren.hua: line 4: `Hold()` names none of the 1 value(s) of `Hold`')
Rej "pass_paren.hua" 1 @('pass_paren.hua: line 11: `Pass()` names none of the 1 value(s) of `Pass`')
Rej "mod_paren.hua" 1 @('mod_paren.hua: line 6: `u26_shapes.Circle()` names none of the 1 value(s) of `u26_shapes.Circle`')
Rej "multi_paren.hua" 1 @('multi_paren.hua: line 10: `Bad()` names none of the 1 value(s) of `Bad`')
Quiet "good_paren_ok.hua"
Quiet "u26_shapes.hua"
Rej "map_neg_key.hua" 1 @('map_neg_key.hua: line 3: `-1` is in this map twice')
if ($fail -eq 0) { Write-Host "PASS silent26 (Windows)" } else { exit 1 }
