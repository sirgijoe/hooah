# B74: `hua test <folder>` checks every .hua file in the folder, also one without examples; its errors are printed and the exit code is 1.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$Hua = Join-Path $Root "hua.ps1"
$fail = 0
function Test-Folder($d) {
    $o = @(& powershell -NoProfile -ExecutionPolicy Bypass -File $Hua test $d 2>&1 | ForEach-Object { "$_" })
    @{ rc = $LASTEXITCODE; text = ($o -join "`n") }
}
Set-Location -LiteralPath $Root
$r = Test-Folder "compiler/tests/folder_test/only"
if ($r.rc -ne 1 -or -not $r.text.Contains("broken.hua") -or -not $r.text.Contains("1 files, 1 FAIL (broken.hua) (1 without examples)")) { Write-Host "FAIL folder_test only (rc $($r.rc)): $($r.text)"; $fail = 1 }
$r = Test-Folder "compiler/tests/folder_test/mixed"
if ($r.rc -ne 1 -or -not $r.text.Contains("2 files, 1 FAIL (broken.hua) (1 without examples)") -or -not $r.text.Contains("line 3")) { Write-Host "FAIL folder_test mixed (rc $($r.rc)): $($r.text)"; $fail = 1 }
if ($fail -eq 0) { Write-Host "PASS folder_test" }
exit $fail
