# Windows twin of run.sh: SHA-256 twice over the same digests, with the processor's instructions and then the plain C rounds.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$Hua = Join-Path $Root "hua.cmd"
$fail = 0
foreach ($plain in "0", "1") {
    $env:HUA_SHA_PLAIN = $plain
    $out = @(& cmd /c "`"$Hua`" test `"$Root\compiler\tests\sha\sha.hua`" 2>&1" | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0 -or -not ($out -match "22 passed")) { Write-Output "FAIL sha (Windows, HUA_SHA_PLAIN=$plain): $($out[-5..-1] -join ' | ')"; $fail = 1 }
}
Remove-Item Env:\HUA_SHA_PLAIN
if ($fail -eq 0) { Write-Output "sha (Windows): 2 runs, 0 failed" }
exit $fail
