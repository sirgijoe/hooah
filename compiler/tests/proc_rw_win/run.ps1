$ErrorActionPreference = "Continue"
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Set-Location -LiteralPath $root

New-Item -ItemType Directory -Force -Path build\proc_rw_win | Out-Null
$childExe = Join-Path $root "build\proc_rw_win\echo_child.exe"
$b = @(& .\hua.cmd build compiler\tests\proc_rw_win\echo_child.hua -o $childExe 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0) {
    Write-Output "FAIL proc_rw_win: build child failed"
    $b | ForEach-Object { Write-Output $_ }
    exit 1
}

$out = @(& .\hua.cmd run compiler\tests\proc_rw_win\rw_test.hua -- $childExe 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0 -or -not ($out -contains "proc_rw_win ok")) {
    Write-Output "FAIL proc_rw_win (exit $LASTEXITCODE)"
    $out | ForEach-Object { Write-Output $_ }
    exit 1
}

$pl = @(& .\hua.cmd run compiler\tests\rv_faults\proc_lines_real.hua 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0 -or -not ($pl -contains "proc_lines_real ok")) {
    Write-Output "FAIL proc_rw_win: proc_lines_real.hua failed"
    $pl | ForEach-Object { Write-Output $_ }
    exit 1
}

Write-Output "PASS proc_rw_win"
exit 0
