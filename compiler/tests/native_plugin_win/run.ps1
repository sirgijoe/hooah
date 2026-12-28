$ErrorActionPreference = "Continue"
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Set-Location -LiteralPath $root

# 1. Native demo plugin (36 examples)
$nd = @(& .\hua.cmd test plugins\nativedemo\tests\all.hua 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0 -or (($nd -join "`n") -notmatch '36 passed')) {
    Write-Output "FAIL native_plugin_win: nativedemo failed (exit $LASTEXITCODE)"
    $nd | ForEach-Object { Write-Output $_ }
    exit 1
}

# 2. SQLite native plugin (273 examples)
$sq = @(& .\hua.cmd test plugins\sqlite\tests\all.hua 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0 -or (($sq -join "`n") -notmatch '273 passed')) {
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

# 5. The path fence on a real disk, read_only and within, with junctions
$rf = @(& .\hua.cmd run compiler\tests\native_plugin\real_files.hua 2>&1 | ForEach-Object { "$_" })
& cmd /c "rmdir /s /q build\native_plugin_links" 2>$null
if ($rf -cnotcontains "C calls made for the two refused paths: 0" -or $rf -cnotcontains "within: link made true, refused true, C calls 0, inside ok 5" -or $rf -cnotcontains "by name: limited fail -4, full ok 5") {
    Write-Output "FAIL native_plugin_win: the path fence printed:"
    $rf | ForEach-Object { Write-Output $_ }
    exit 1
}

Write-Output "PASS native_plugin_win"
exit 0
