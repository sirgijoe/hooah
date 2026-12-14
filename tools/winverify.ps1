# One Windows check: rebuild from the committed seed (fixpoint), install, run the whole manifest.
# Prints one summary line; the full output is in build\winverify.log.
$ErrorActionPreference = "Continue"
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location -LiteralPath $root
# A drop.zip in the repo root (delivered by Claude) is unpacked first, then removed.
if (Test-Path -LiteralPath "$root\drop.zip") { Expand-Archive -Force -LiteralPath "$root\drop.zip" -DestinationPath $root; Remove-Item -LiteralPath "$root\drop.zip"; Get-ChildItem -LiteralPath "$root\compiler\pending" -Directory -ErrorAction SilentlyContinue | Remove-Item -Recurse -Force }
New-Item -ItemType Directory -Force -Path build | Out-Null
$log = Join-Path $root "build\winverify.log"
# WSL mode: if build\winverify.wsl exists, its first line is a shell command to run inside Ubuntu (WSL) on a fresh copy of this repo
# (copied to ~/hooah-wsl inside WSL, build\ and bin\ left out); the result goes to build\winverify.log. Nothing is rebuilt on Windows.
$wslf = Join-Path $root "build\winverify.wsl"
if (Test-Path -LiteralPath $wslf) {
    $cmd = (Get-Content -LiteralPath $wslf -TotalCount 1); Remove-Item -LiteralPath $wslf
    $src = "/mnt/" + $root.Substring(0,1).ToLower() + ($root.Substring(2) -replace "\\", "/")
    $script = "set -e; mkdir -p ~/hooah-wsl; cd ~/hooah-wsl; tar -C '$src' --exclude=./build --exclude=./bin --exclude=./.git -cf - . | tar -xf -; $cmd"
    wsl -d Ubuntu -- bash -lc $script *> $log
    $c = $LASTEXITCODE
    $lastw = (Get-Content -LiteralPath $log | Select-Object -Last 1)
    Write-Output "WINVERIFY: WSL exit $c ($lastw)"; exit $c
}
# Quick mode: if build\winverify.only lists repo paths (one per line), run just those with hua.cmd test and stop (no rebuild).
$only = Join-Path $root "build\winverify.only"
if (Test-Path -LiteralPath $only) {
    "" | Set-Content -LiteralPath $log
    foreach ($p in (Get-Content -LiteralPath $only | Where-Object { $_.Trim() })) { "=== $p" *>> $log; & "$root\hua.cmd" test $p *>> $log; "exit $LASTEXITCODE" *>> $log }
    Remove-Item -LiteralPath $only
    Write-Output "WINVERIFY: ONLY done (see build\winverify.log)"; exit 0
}
& "$root\compiler\rebuild.cmd" -Install *> $log
$rebuildOk = ($LASTEXITCODE -eq 0) -and (Select-String -Path $log -Pattern "self-hosting verified" -Quiet)
if (-not $rebuildOk) { Write-Output "WINVERIFY: FAIL (rebuild or fixpoint; see build\winverify.log)"; exit 1 }
& "$root\tools\run_manifest.ps1" *>> $log
$last = (Get-Content -LiteralPath $log | Select-Object -Last 1)
if ($last -match "^run_manifest: \d+ fixtures, 0 failed") { Write-Output "WINVERIFY: PASS ($last)"; exit 0 }
# On failure, also append the output of each failed `pass` fixture so the cause is in the log.
foreach ($l in (Get-Content -LiteralPath $log | Where-Object { $_ -match "^FAIL pass (\S+)" })) { if ($l -match "^FAIL pass (\S+)") { "=== RERUN $($Matches[1])" *>> $log; & "$root\hua.cmd" test $Matches[1] *>> $log } }
Write-Output "WINVERIFY: FAIL ($last; see build\winverify.log)"; exit 1
