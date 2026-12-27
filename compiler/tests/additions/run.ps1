# Windows: the core additions of Dec 2026 on a real disk (pure.hua's examples run from the fixture list).
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$Hua = Join-Path $Root "hua.cmd"
$Work = Join-Path ([IO.Path]::GetTempPath()) ("additions_" + [Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $Work | Out-Null
Copy-Item -LiteralPath (Join-Path $PSScriptRoot "real.hua") -Destination $Work
Set-Location -LiteralPath $Work
$got = @(& cmd /c "`"$Hua`" run real.hua 2>nul <nul" | ForEach-Object { "$_" })
$rc = $LASTEXITCODE
Set-Location -LiteralPath $Root
Remove-Item -LiteralPath $Work -Recurse -Force -ErrorAction SilentlyContinue
$want = @('os windows', 'setup Pass(Nothing) Pass(Nothing)', 'read 789 234 []', 'limited 89 fs.Denied(path: "../x")', 'missing fs.NotFound(path: "none")', 'zip Fail(fs.NotFound(path: "none")) Fail(fs.NotFound(path: "none"))', 'folder fs.NotFound(path: "d")', 'zip Fail(fs.NotFound(path: "none")) Fail(fs.NotFound(path: "none"))', 'backslash Pass(Nothing) Pass(["d", "real.hua", "x"])', 'safe names refused: []')
$diff = @(Compare-Object -ReferenceObject $want -DifferenceObject $got -CaseSensitive -SyncWindow 0)
if ($rc -ne 0 -or $diff.Count -ne 0) {
    Write-Output "FAIL additions (Windows): exit $rc"
    $got | ForEach-Object { Write-Output $_ }
    exit 1
}
Write-Output "additions (Windows): $($want.Count) lines, 0 failed"
exit 0
