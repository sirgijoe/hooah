# Windows: what open_default refuses (opening something would put a window on the screen, so no case here opens).
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$Hua = Join-Path $Root "hua.cmd"
$Work = Join-Path ([IO.Path]::GetTempPath()) ("open_default_" + [Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $Work | Out-Null
Copy-Item -LiteralPath (Join-Path $PSScriptRoot "real.hua") -Destination $Work
Set-Content -LiteralPath (Join-Path $Work "x.hua_no_program") -Value "x"
Set-Location -LiteralPath $Work
$got = @(& cmd /c "`"$Hua`" run real.hua -- x.hua_no_program 2>nul <nul" | ForEach-Object { "$_" })
$rc = $LASTEXITCODE
Set-Location -LiteralPath $Root
Remove-Item -LiteralPath $Work -Recurse -Force -ErrorAction SilentlyContinue
$none = "open: no such file or folder (a web address starts with http:// or https://)"
$want = @("empty: open: nothing named", "missing: $none", "command: open: not a file name on Windows", "other address: open: not a file name on Windows", "x.hua_no_program: open: the system has no program that opens it")
if ($rc -ne 0 -or @(Compare-Object -ReferenceObject $want -DifferenceObject $got -CaseSensitive -SyncWindow 0).Count -ne 0) {
    Write-Output "FAIL open_default (Windows): exit $rc"
    $got | ForEach-Object { Write-Output $_ }
    exit 1
}
Write-Output "open_default (Windows): $($want.Count) lines, 0 failed"
exit 0
