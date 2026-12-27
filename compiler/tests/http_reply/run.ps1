# Windows twin of run.sh: reply headers, the final address, no_redirects and with_max_bytes answer as on Linux and macOS (http_reply.expected).
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$Hua = Join-Path $Root "hua.cmd"
$D = Join-Path $Root "compiler\tests\http_reply"
$T = Join-Path $Root "build\http_reply_win"
if (Test-Path -LiteralPath $T) { & cmd /c "rmdir /s /q `"$T`"" }
New-Item -ItemType Directory -Force $T | Out-Null
$fail = 0; $n = 0
$built = @(& cmd /c "`"$Hua`" build `"$D\http_reply.hua`" -OutExe `"$T\http_reply.exe`" 2>&1" | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0) { Write-Output "FAIL http_reply (Windows): does not build: $($built -join ' | ')"; exit 1 }
$lines = @(& cmd /c "`"$T\http_reply.exe`" `"$T\http_reply.exe`" 2>&1" | ForEach-Object { "$_" })
foreach ($want in @(Get-Content -LiteralPath "$D\http_reply.expected")) {
    $n++
    if ($lines -cnotcontains $want) {
        $start = $want.Substring(0, $want.IndexOf(":") + 1)
        Write-Output "FAIL http_reply (Windows): wanted [$want], got [$($lines | Where-Object { $_.StartsWith($start) } | Select-Object -First 1)]"; $fail = 1
    }
}
if ($lines.Count -ne $n) { Write-Output "FAIL http_reply (Windows): $($lines.Count) lines, wanted $n"; $fail = 1 }
& cmd /c "rmdir /s /q `"$T`""
if ($fail -eq 0) { Write-Output "http_reply (Windows): $n checks, 0 failed" }
exit $fail
