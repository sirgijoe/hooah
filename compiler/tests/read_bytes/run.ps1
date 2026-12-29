# client.read_bytes and runner.read_bytes for real (C22), Windows twin of run.sh.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$T = Join-Path $Root "build\read_bytes_win"
New-Item -ItemType Directory -Force $T | Out-Null
$Live = Join-Path $T "live.exe"
& (Join-Path $Root "hua.cmd") build (Join-Path $PSScriptRoot "live.hua") -o $Live 2>&1 | Out-Null
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL read_bytes (Windows): live.hua does not build"; exit 1 }
$o = @(& cmd /c "`"$Live`" live.exe 2>&1" | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0 -or @($o | Where-Object { $_ -match "^ok " }).Count -ne 6 -or ($o -match "^FAIL")) { Write-Host "FAIL read_bytes (Windows): $($o -join ' | ')"; exit 1 }
Write-Host "PASS read_bytes (Windows)"
exit 0
