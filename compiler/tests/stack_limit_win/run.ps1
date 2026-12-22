$ErrorActionPreference = "Continue"
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Set-Location -LiteralPath $root

$out = @(& .\hua.cmd run compiler\tests\stack_limit_win\stack_test.hua 2>&1 | ForEach-Object { "$_" })
$rc = $LASTEXITCODE
$joined = ($out -join "`n")
if ($rc -eq 0 -or ($joined -notmatch 'R815')) {
    Write-Output "FAIL stack_limit_win: expected R815 fault (rc=$rc)"
    $out | ForEach-Object { Write-Output $_ }
    exit 1
}
Write-Output "PASS stack_limit_win"
exit 0
