# Group 25 (Dec 2026): the checks of run.sh for hua.ps1 / bin\hua.exe. Written on Linux; first Windows run PASS Dec 20 2026 (tools\run_winsuites.ps1).
# Reject fixtures give exactly the error lines listed; warn fixtures give exactly one warning; quiet fixtures check with no warning.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$Hua = Join-Path $Root "hua.ps1"
$D = Join-Path $Root "compiler\tests\silent25"
$fail = 0
function Bad($m) { Write-Host "FAIL silent25 (Windows): $m"; $script:fail = 1 }
function Hua { $script:out = @(& powershell -NoProfile -ExecutionPolicy Bypass -File $Hua @args 2>&1 | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE }
function Rej($f, $n, [string[]]$texts) {
    Hua check (Join-Path $D $f)
    $errs = @($script:out | Where-Object { $_ -match ': line [0-9]+: ' })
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
    Hua test (Join-Path $D $f)
    if ($script:rc -ne 0) { Bad "$f test (rc $($script:rc)): $($script:out -join ' | ')" }
}
# S1 audit F2
Warn1 "f2_member.hua" 'f2_member.hua: line 4: warning: `//` starts a comment here, so `k` is ignored; for integer division write `div`; for text join use `+`'
Warn1 "f2_paren.hua" 'f2_paren.hua: line 4: warning: `//` starts a comment here, so `n` is ignored; for integer division write `div`; for text join use `+`'
Warn1 "f2_text.hua" 'f2_text.hua: line 4: warning: `//` starts a comment here, so `"/catalog.json"` is ignored; for integer division write `div`; for text join use `+`'
Quiet "f2_words_ok.hua"
# S2 probe f10_alias
Rej "alias_std.hua" 1 @('alias_std.hua: line 2: `use json as zq`: a standard module keeps its own name; write `use json`')
Rej "alias_user.hua" 1 @('alias_user.hua: line 2: `use g25_helper as hp` names the module `hp`, so `g25_helper` is unknown in this file; write `hp.` where the code says `g25_helper.`, or remove ` as hp`')
Quiet "g25_helper.hua"
# S3 cascade
Rej "cascade_header.hua" 1 @('cascade_header.hua: line 2: expected `(` after `rule Int` (skipped 5 lines of the body, up to the `end` on line 8)')
Rej "cascade_stray.hua" 1 @('cascade_stray.hua: line 2: unexpected top-level `rules` (skipped 4 lines of the body, up to the `end` on line 7)')
Rej "cascade_fold.hua" 1 @('cascade_fold.hua: line 6: unexpected top-level `print` (and the next 2 lines, to line 9)')
Rej "cascade_two_roots.hua" 2 @('cascade_two_roots.hua: line 2: expected `(` after `rule Int` (skipped 2 lines of the body, up to the `end` on line 5)', 'cascade_two_roots.hua: line 7: unexpected top-level `rules` (skipped 1 line of the body, up to the `end` on line 9)')
if ($fail -eq 0) { Write-Host "PASS silent25 (Windows)" } else { exit 1 }
