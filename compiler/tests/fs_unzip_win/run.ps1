$ErrorActionPreference = "Continue"
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Set-Location -LiteralPath $root

Remove-Item -Recurse -Force build\zip_api -ErrorAction SilentlyContinue
$out = @(& .\hua.cmd run compiler\tests\zip_api.hua 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0) {
    Write-Output "FAIL fs_unzip_win: zip_api.hua exited $LASTEXITCODE"
    $out | ForEach-Object { Write-Output $_ }
    exit 1
}
$bad = @($out | Where-Object { $_ -match 'failed|wrong' })
if ($bad.Count -gt 0) {
    Write-Output "FAIL fs_unzip_win: $($bad[0])"
    exit 1
}
if (-not ($out -contains "zip api ok")) {
    Write-Output "FAIL fs_unzip_win: missing 'zip api ok'"
    exit 1
}

# Also exercise unzip_atomic.hua on Windows
Remove-Item -Recurse -Force build\unzip_atomic -ErrorAction SilentlyContinue
$ua = @(& .\hua.cmd run compiler\tests\rv_faults\unzip_atomic.hua 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0 -or -not ($ua -contains "unzip_atomic ok") -or ($ua -match '^WRONG').Count -gt 0) {
    Write-Output "FAIL fs_unzip_win: unzip_atomic.hua failed"
    $ua | ForEach-Object { Write-Output $_ }
    exit 1
}

Write-Output "PASS fs_unzip_win"
exit 0
