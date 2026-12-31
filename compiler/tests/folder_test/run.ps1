# B74: `hua test <folder>` checks every .hua file in the folder, also one without examples; its errors are printed and the exit code is 1.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$Hua = Join-Path $Root "hua.ps1"
$fail = 0
function Test-Folder($d, $cmd = "test", $flags = @()) {
    $o = @(& powershell -NoProfile -ExecutionPolicy Bypass -File $Hua $cmd $d @flags 2>&1 | ForEach-Object { "$_" })
    @{ rc = $LASTEXITCODE; text = ($o -join "`n") }
}
Set-Location -LiteralPath $Root
$r = Test-Folder "compiler/tests/folder_test/only"
if ($r.rc -ne 1 -or -not $r.text.Contains("broken.hua") -or -not $r.text.Contains("1 files, 1 FAIL (broken.hua) (1 without examples)")) { Write-Host "FAIL folder_test only (rc $($r.rc)): $($r.text)"; $fail = 1 }
$r = Test-Folder "compiler/tests/folder_test/mixed"
if ($r.rc -ne 1 -or -not $r.text.Contains("2 files, 1 FAIL (broken.hua) (1 without examples)") -or -not $r.text.Contains("line 3")) { Write-Host "FAIL folder_test mixed (rc $($r.rc)): $($r.text)"; $fail = 1 }
# a folder with no tests says so (also no .hua at all); the note about --recursive is one plain line, not a PowerShell error
$T = Join-Path ([System.IO.Path]::GetTempPath()) ("hua_ft_" + [System.Guid]::NewGuid().ToString("N"))
$ex = ">> one() == 1`nrule one() Int`n    1`nend`n`nrule main(sys)`n    sys.print(Text(one()))`nend`n"
foreach ($d in "empty", "other\hollow", "top\sub", "two\a", "two\b", "under\sub") { $null = New-Item -ItemType Directory -Force (Join-Path $T $d) }
[System.IO.File]::WriteAllText((Join-Path $T "other\readme.txt"), "x")
foreach ($f in "top\a.hua", "top\sub\b.hua", "two\t.hua", "two\a\a.hua", "two\b\b.hua", "under\sub\b.hua") { [System.IO.File]::WriteAllText((Join-Path $T $f), $ex) }
function Test-Case($name, $d, $rc, $want, $cmd = "test", $flags = @()) {
    $r = Test-Folder (Join-Path $T $d) $cmd $flags
    $bad = $r.rc -ne $rc -or $r.text -match "NativeCommandError|CategoryInfo|hua\.exe :"
    foreach ($w in $want) { if (-not $r.text.Contains($w)) { $bad = $true } }
    if ($bad) { Write-Host "FAIL folder_test $name (rc $($r.rc)): $($r.text)"; $script:fail = 1 }
}
Test-Case "empty" "empty" 1 @("no .hua files with examples")
Test-Case "empty recursive" "empty" 1 @("no .hua files with examples") "test" @("--recursive")
Test-Case "no hua files" "other" 1 @("no .hua files with examples")
Test-Case "empty status" "empty" 0 @("tests: no .hua files with examples") "status"
Test-Case "note" "top" 0 @("note: 1 subfolder with examples was not tested; add --recursive", "1 files pass")
Test-Case "note plural" "two" 0 @("note: 2 subfolders with examples were not tested; add --recursive", "1 files pass")
Test-Case "note only" "under" 1 @("note: 1 subfolder with examples was not tested; add --recursive", "no .hua files with examples")
Remove-Item -LiteralPath $T -Recurse -Force
if ($fail -eq 0) { Write-Host "PASS folder_test" }
exit $fail
