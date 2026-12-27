# The secrets plugin on the real Windows Credential Manager (real_store.hua), each step in its own process, and the symbol audit.
# It stores only under a service hooah-test-<number> and deletes that at the end.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$env:HUA_PLUGIN_ROOT = Join-Path $Root "plugins"
$T = Join-Path $Root "build\secrets_win"
$S = "hooah-test-$PID"
$fail = 0
if (Test-Path -LiteralPath $T) { Remove-Item -Recurse -Force -LiteralPath $T }
New-Item -ItemType Directory -Force "$T\cwd" | Out-Null
$u = @(& .\hua.cmd test plugins\secrets\tests\all.hua 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0) { Write-Output "FAIL secrets_plugin (Windows): unit tests: $($u -join ' | ')"; $fail = 1 }
$o = @(& cmd /c "`"$Root\hua.cmd`" build compiler\tests\secrets_plugin\real_store.hua -OutExe `"$T\rs.exe`" 2>&1" | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0) { Write-Output "FAIL secrets_plugin (Windows): does not build: $($o -join ' | ')"; exit 1 }
Push-Location -LiteralPath "$T\cwd"
$f = @(& "$T\rs.exe" $S fence)
if (@($f | Where-Object { $_ -match ': NeedsFullFiles: ' }).Count -ne 2) { Write-Output "FAIL secrets_plugin (Windows): a fake or limited fs.Files opened the store: $($f -join ' | ')"; $fail = 1 }
$first = "$(& "$T\rs.exe" $S set)"
if ($first -like "NotAvailable: *") { Write-Output "note secrets_plugin (Windows): the real store was NOT tested here: $first" }
else {
    # through cmd and a file, so PowerShell does not change the characters
    & cmd /c "(..\rs.exe $S set & ..\rs.exe $S get & ..\rs.exe $S limits & ..\rs.exe $S delete & ..\rs.exe $S get) > ..\real.txt 2>&1"
    $got = [IO.File]::ReadAllText("$T\real.txt").Replace("`r`n", "`n")
    $want = [IO.File]::ReadAllText("$Root\compiler\tests\secrets_plugin\want_all.expected").Replace("`r`n", "`n")
    if ($got -cne $want) { Write-Output "FAIL secrets_plugin (Windows): the real store printed: $($got.Replace("`n", ' | '))"; $fail = 1 }
}
& "$T\rs.exe" $S delete | Out-Null
$made = @(Get-ChildItem -Force -LiteralPath "$T\cwd")
if ($made.Count -ne 0) { Write-Output "FAIL secrets_plugin (Windows): files in the current folder: $($made.Name -join ' ')"; $fail = 1 }
Pop-Location
$au = @(& powershell -NoProfile -ExecutionPolicy Bypass -File tools\plugin_audit.ps1 plugins\secrets 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0) { Write-Output "FAIL secrets_plugin (Windows): plugin_audit.ps1: $($au -join ' | ')"; $fail = 1 }
Remove-Item -Recurse -Force -LiteralPath $T -ErrorAction SilentlyContinue
if ($fail -eq 0) { Write-Output "secrets_plugin (Windows): ok ($first)" }
exit $fail
