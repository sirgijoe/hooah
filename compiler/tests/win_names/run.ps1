# Windows: names that are not ordinary files there are fs.BadPath (names.hua prints every case).
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$Hua = Join-Path $Root "hua.cmd"
$Work = Join-Path ([IO.Path]::GetTempPath()) ("win_names_" + [Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $Work | Out-Null
Copy-Item -LiteralPath (Join-Path $PSScriptRoot "names.hua") -Destination $Work
Set-Location -LiteralPath $Work
$got = @(& cmd /c "`"$Hua`" run names.hua 2>nul <nul" | ForEach-Object { "$_" })
$rc = $LASTEXITCODE
$want = @(Get-Content -LiteralPath (Join-Path $PSScriptRoot "expected_win.txt") -Encoding UTF8)
$diff = @(Compare-Object -ReferenceObject $want -DifferenceObject $got -CaseSensitive -SyncWindow 0)
Set-Location -LiteralPath $Root
Remove-Item -LiteralPath $Work -Recurse -Force -ErrorAction SilentlyContinue
if ($rc -ne 0 -or $diff.Count -ne 0) {
    Write-Output "FAIL win_names (Windows): exit $rc, $($diff.Count) line(s) differ"
    $diff | Select-Object -First 10 | ForEach-Object { Write-Output "$($_.SideIndicator) $($_.InputObject)" }
    exit 1
}
Write-Output "win_names (Windows): $($want.Count) lines, 0 failed"
exit 0
