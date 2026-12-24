# Windows twin of run.sh: the http client keeps the same rules as on Linux and macOS (http_same.expected).
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$Hua = Join-Path $Root "hua.cmd"
$D = Join-Path $Root "compiler\tests\http_same"
$T = Join-Path $Root "build\http_same_win"
if (Test-Path -LiteralPath $T) { & cmd /c "rmdir /s /q `"$T`"" }
New-Item -ItemType Directory -Force $T | Out-Null
$fail = 0; $n = 0
$built = @(& cmd /c "`"$Hua`" build `"$D\http_same.hua`" -OutExe `"$T\http_same.exe`" 2>&1" | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0) { Write-Output "FAIL http_same (Windows): does not build: $($built -join ' | ')"; exit 1 }
$lines = @(& cmd /c "`"$T\http_same.exe`" `"$T\http_same.exe`" 2>&1" | ForEach-Object { "$_" })
foreach ($want in @(Get-Content -LiteralPath "$D\http_same.expected")) {
    $n++
    if ($lines -cnotcontains $want) {
        $start = $want.Substring(0, $want.IndexOf(":") + 1)
        Write-Output "FAIL http_same (Windows): wanted [$want], got [$($lines | Where-Object { $_.StartsWith($start) } | Select-Object -First 1)]"; $fail = 1
    }
}
if ($lines.Count -ne $n) { Write-Output "FAIL http_same (Windows): $($lines.Count) lines, wanted $n"; $fail = 1 }
& cmd /c "rmdir /s /q `"$T`""
if ($fail -eq 0) { Write-Output "http_same (Windows): $n checks, 0 failed" }
exit $fail
