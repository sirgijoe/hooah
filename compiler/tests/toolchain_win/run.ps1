$ErrorActionPreference = "Continue"
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Set-Location -LiteralPath $root

# 1. hua.cmd toolchain status (0 if installed, 1 if not installed; never 2 usage error)
$st = @(& .\hua.cmd toolchain status 2>&1 | ForEach-Object { "$_" })
$strc = $LASTEXITCODE
if ($strc -ne 0 -and $strc -ne 1) {
    Write-Output "FAIL toolchain_win: toolchain status exited $strc"
    $st | ForEach-Object { Write-Output $_ }
    exit 1
}
if (($st -join "`n") -notmatch 'installed') {
    Write-Output "FAIL toolchain_win: unexpected status output: $($st -join ' ')"
    exit 1
}

# 2. hua.cmd toolchain bad -> usage exit 2
$bd = @(& .\hua.cmd toolchain badsub 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 2) {
    Write-Output "FAIL toolchain_win: bad subcommand exited $LASTEXITCODE (want 2)"
    exit 1
}

# 3. HUA_CC=msvc build branch
New-Item -ItemType Directory -Force -Path build\toolchain_win | Out-Null
$exe = Join-Path $root "build\toolchain_win\ok.exe"
$env:HUA_CC = "msvc"
$bo = @(& .\hua.cmd build compiler\tests\diag_flags_win\ok_prog.hua -o $exe 2>&1 | ForEach-Object { "$_" })
$brc = $LASTEXITCODE
Remove-Item Env:\HUA_CC -ErrorAction SilentlyContinue
if ($brc -ne 0 -or -not (Test-Path -LiteralPath $exe)) {
    Write-Output "FAIL toolchain_win: HUA_CC=msvc build failed (exit $brc)"
    $bo | ForEach-Object { Write-Output $_ }
    exit 1
}

Write-Output "PASS toolchain_win"
exit 0
