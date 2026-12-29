# hp_window, Windows twin of run.sh.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$T = Join-Path $Root "build\plugin_window_win"
New-Item -ItemType Directory -Force $T | Out-Null
$oldRoot = $env:HUA_PLUGIN_ROOT
$env:HUA_PLUGIN_ROOT = Join-Path $PSScriptRoot "shipped"
try {
    $Live = Join-Path $T "live.exe"
    & (Join-Path $Root "hua.cmd") build (Join-Path $PSScriptRoot "live.hua") -o $Live 2>&1 | Out-Null
    if ($LASTEXITCODE -ne 0) { Write-Host "FAIL plugin_window (Windows): live.hua does not build"; exit 1 }
    $o = @(& cmd /c "`"$Live`" 2>&1" | ForEach-Object { "$_" })
} finally { $env:HUA_PLUGIN_ROOT = $oldRoot }
if (-not ($o -contains "ok hp_window")) { Write-Host "FAIL plugin_window (Windows): $($o -join ' | ')"; exit 1 }
Write-Host "PASS plugin_window (Windows)"
exit 0
