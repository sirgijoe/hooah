# One Windows check: rebuild from the committed seed (fixpoint), install, run the whole manifest.
# Prints one summary line; the full output is in build\winverify.log.
$ErrorActionPreference = "Continue"
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location -LiteralPath $root
# A drop.zip in the repo root (delivered by Claude) is unpacked first, then removed.
if (Test-Path -LiteralPath "$root\drop.zip") { Expand-Archive -Force -LiteralPath "$root\drop.zip" -DestinationPath $root; Remove-Item -LiteralPath "$root\drop.zip"; Get-ChildItem -LiteralPath "$root\compiler\pending" -Directory -ErrorAction SilentlyContinue | Remove-Item -Recurse -Force }
New-Item -ItemType Directory -Force -Path build | Out-Null
$log = Join-Path $root "build\winverify.log"
& "$root\compiler\rebuild.cmd" -Install *> $log
$rebuildOk = ($LASTEXITCODE -eq 0) -and (Select-String -Path $log -Pattern "self-hosting verified" -Quiet)
if (-not $rebuildOk) { Write-Output "WINVERIFY: FAIL (rebuild or fixpoint; see build\winverify.log)"; exit 1 }
& "$root\tools\run_manifest.ps1" *>> $log
$last = (Get-Content -LiteralPath $log | Select-Object -Last 1)
if ($last -match "^run_manifest: \d+ fixtures, 0 failed") { Write-Output "WINVERIFY: PASS ($last)"; exit 0 }
Write-Output "WINVERIFY: FAIL ($last; see build\winverify.log)"; exit 1
