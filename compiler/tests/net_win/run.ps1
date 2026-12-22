$ErrorActionPreference = "Continue"
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Set-Location -LiteralPath $root

New-Item -ItemType Directory -Force -Path build\net_win | Out-Null
$exe = Join-Path $root "build\net_win\driver.exe"
$b = @(& .\hua.cmd build compiler\tests\net_real\driver.hua -o $exe 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0) {
    Write-Output "FAIL net_win: build failed"
    $b | ForEach-Object { Write-Output $_ }
    exit 1
}

$out = @(& $exe self 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0) {
    Write-Output "FAIL net_win: driver self exited $LASTEXITCODE"
    $out | ForEach-Object { Write-Output $_ }
    exit 1
}
$bad = @($out | Where-Object { $_ -match '^FAIL' })
if ($bad.Count -gt 0) {
    Write-Output "FAIL net_win: $($bad[0])"
    exit 1
}
$okCount = @($out | Where-Object { $_ -match '^ok ' }).Count
if ($okCount -lt 21) {
    Write-Output "FAIL net_win: only $okCount checks passed"
    exit 1
}
Write-Output "PASS net_win ($okCount checks)"
exit 0
