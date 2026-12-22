$ErrorActionPreference = "Continue"
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Set-Location -LiteralPath $root

$out = @(& .\hua.cmd run compiler\tests\fs_info_copy.hua 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0) {
    Write-Output "FAIL fs_copy_win: fs_info_copy.hua exited $LASTEXITCODE"
    $out | ForEach-Object { Write-Output $_ }
    exit 1
}
$wrong = @($out | Where-Object { $_ -match '^WRONG' })
if ($wrong.Count -gt 0) {
    Write-Output "FAIL fs_copy_win: $($wrong[0])"
    exit 1
}
if (-not ($out -contains "fs_info_copy ok")) {
    Write-Output "FAIL fs_copy_win: missing 'fs_info_copy ok'"
    exit 1
}
Write-Output "PASS fs_copy_win"
exit 0
