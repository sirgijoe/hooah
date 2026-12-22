$ErrorActionPreference = "Continue"
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Set-Location -LiteralPath $root

# 1. Native demo plugin (34 examples)
$nd = @(& .\hua.cmd test plugins\nativedemo\tests\all.hua 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0 -or (($nd -join "`n") -notmatch '34 passed')) {
    Write-Output "FAIL native_plugin_win: nativedemo failed (exit $LASTEXITCODE)"
    $nd | ForEach-Object { Write-Output $_ }
    exit 1
}

# 2. SQLite native plugin (257 examples)
$sq = @(& .\hua.cmd test plugins\sqlite\tests\all.hua 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0 -or (($sq -join "`n") -notmatch '257 passed')) {
    Write-Output "FAIL native_plugin_win: sqlite failed (exit $LASTEXITCODE)"
    $sq | ForEach-Object { Write-Output $_ }
    exit 1
}

# 3. tools/plugin_audit.ps1 on plugins/sqlite (from a plain prompt)
$au = @(& powershell -NoProfile -ExecutionPolicy Bypass -File tools\plugin_audit.ps1 plugins\sqlite 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0 -or (($au -join "`n") -notmatch 'plugin_audit: ok')) {
    Write-Output "FAIL native_plugin_win: plugin_audit.ps1 failed (exit $LASTEXITCODE)"
    $au | ForEach-Object { Write-Output $_ }
    exit 1
}

# 4. Negative proof: adding one forbidden call (system) to a copy of nativedemo is rejected by plugin_audit.ps1
$Tmp = Join-Path ([System.IO.Path]::GetTempPath()) ("plug_audit_neg_" + [guid]::NewGuid().ToString("N"))
try {
    Copy-Item -Recurse -Force (Join-Path $root "plugins\nativedemo") $Tmp
    $cFile = Join-Path $Tmp "native\shim.c"
    Add-Content -LiteralPath $cFile -Value "`nint hua_bad_probe(const char* s) { return system(s); }`n"
    $neg = @(& powershell -NoProfile -ExecutionPolicy Bypass -File tools\plugin_audit.ps1 $Tmp 2>&1 | ForEach-Object { "$_" })
    if ($LASTEXITCODE -eq 0 -or (($neg -join "`n") -notmatch 'calls:.*\bsystem\b')) {
        Write-Output "FAIL native_plugin_win: plugin_audit.ps1 did not reject forbidden call `system` (exit $LASTEXITCODE)"
        $neg | ForEach-Object { Write-Output $_ }
        exit 1
    }
} finally {
    Remove-Item -Recurse -Force $Tmp -ErrorAction SilentlyContinue
}

Write-Output "PASS native_plugin_win"
exit 0
