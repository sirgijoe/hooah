$ErrorActionPreference = "Continue"
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Set-Location -LiteralPath $root

# 1. hua diagnose on a failing file
$dout = @(& .\hua.cmd diagnose compiler\tests\diag_flags_win\fail_prog.hua 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 1 -or (($dout -join "`n") -notmatch 'add_one')) {
    Write-Output "FAIL diag_flags_win: diagnose failed (exit $LASTEXITCODE)"
    $dout | ForEach-Object { Write-Output $_ }
    exit 1
}

# 2. HUA_TEST_TIMEOUT=0 + --timings on hua test
$env:HUA_TEST_TIMEOUT = "0"
$tout = @(& .\hua.cmd test compiler\tests\diag_flags_win\ok_prog.hua --timings 2>&1 | ForEach-Object { "$_" })
$trc = $LASTEXITCODE
Remove-Item Env:\HUA_TEST_TIMEOUT -ErrorAction SilentlyContinue
if ($trc -ne 0 -or (($tout -join "`n") -notmatch '1 example')) {
    Write-Output "FAIL diag_flags_win: test HUA_TEST_TIMEOUT=0 --timings failed (exit $trc)"
    $tout | ForEach-Object { Write-Output $_ }
    exit 1
}

# 3. hua check --timings
$cout = @(& .\hua.cmd check compiler\tests\diag_flags_win\ok_prog.hua --timings 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0) {
    Write-Output "FAIL diag_flags_win: check --timings failed (exit $LASTEXITCODE)"
    $cout | ForEach-Object { Write-Output $_ }
    exit 1
}

# 4. hua build -Gui
New-Item -ItemType Directory -Force -Path build\diag_flags_win | Out-Null
$guiExe = Join-Path $root "build\diag_flags_win\ok_gui.exe"
$bout = @(& .\hua.cmd build compiler\tests\diag_flags_win\ok_prog.hua -o $guiExe -Gui 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $guiExe)) {
    Write-Output "FAIL diag_flags_win: build -Gui failed (exit $LASTEXITCODE)"
    $bout | ForEach-Object { Write-Output $_ }
    exit 1
}

Write-Output "PASS diag_flags_win"
exit 0
