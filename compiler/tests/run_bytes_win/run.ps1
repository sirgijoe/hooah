# `hua run` must hand the program's output on byte for byte, keep its exit code, and still be capturable from PowerShell.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$T = Join-Path $Root "build\run_bytes_win"
New-Item -ItemType Directory -Force $T | Out-Null
$fail = 0
& cmd /c ".\hua.cmd run compiler\tests\run_bytes_win\probe.hua > `"$T\out.bin`""
$code = $LASTEXITCODE
$hex = ([System.IO.File]::ReadAllBytes("$T\out.bin") | ForEach-Object { $_.ToString("x2") }) -join ""
if ($hex -ne "00ff80410a42") { Write-Output "FAIL run_bytes_win: bytes are $hex, not 00ff80410a42"; $fail = 1 }
if ($code -ne 3) { Write-Output "FAIL run_bytes_win: exit code $code, not 3"; $fail = 1 }
Set-Content -LiteralPath "$T\text.hua" -Value "rule main(sys)`n    sys.print(`"one`")`n    sys.print(`"two`")`nend" -Encoding ascii
$got = @(& .\hua.ps1 run "$T\text.hua")
if (($got -join "|") -ne "one|two") { Write-Output "FAIL run_bytes_win: capture in PowerShell gave '$($got -join "|")'"; $fail = 1 }
if ($fail -eq 0) { Write-Output "PASS run_bytes_win (3 checks)" }
exit $fail
