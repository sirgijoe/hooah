$ErrorActionPreference = "Stop"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$out = & (Join-Path $Root "hua.cmd") run (Join-Path $Root "compiler\tests\fs_error_conformance.hua") 2>&1 | ForEach-Object { "$_" }
$rc = $LASTEXITCODE
$out | ForEach-Object { Write-Output $_ }
if ($rc -ne 0) { Write-Output "FAIL fs_err_win: exit $rc"; exit $rc }
if (-not ($out -match "PASS fs_error_conformance")) { Write-Output "FAIL fs_err_win: missing PASS line"; exit 1 }
Write-Output "PASS fs_err_win"
exit 0
