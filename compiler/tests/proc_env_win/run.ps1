$ErrorActionPreference = "Continue"
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Set-Location -LiteralPath $root

$env:HUA_E_PARENT = "parent"
$env:HUA_E_OVER = "parent"
Remove-Item Env:\HUA_E_NEW -ErrorAction SilentlyContinue
Remove-Item Env:\HUA_E_LATER -ErrorAction SilentlyContinue

$out = @(& .\hua.cmd run compiler\tests\proc_env_win\env_test.hua 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0 -or -not ($out -contains "proc_env_win ok")) {
    Write-Output "FAIL proc_env_win (exit $LASTEXITCODE)"
    $out | ForEach-Object { Write-Output $_ }
    exit 1
}
Write-Output "PASS proc_env_win"
exit 0
