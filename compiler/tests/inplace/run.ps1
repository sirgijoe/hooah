# Windows twin of run.sh: copies are counted (HUA_COPY_STATS=1), not timed.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$T = Join-Path $Root "build\inplace_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force }
New-Item -ItemType Directory -Force $T | Out-Null
$fail = 0; $n = 0; $savedTyped = $env:HUA_TYPED
foreach ($ty in "1", "0") {
    $env:HUA_TYPED = $ty
    $o = @(& cmd /c "`"$Root\hua.cmd`" build `"$Root\compiler\tests\inplace\copies.hua`" -OutExe `"$T\c$ty.exe`" 2>&1" | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0) { Write-Host "FAIL inplace: copies.hua does not build: $($o -join ' | ')"; $env:HUA_TYPED = $savedTyped; exit 1 }
    $env:HUA_COPY_STATS = "1"
    foreach ($m in @(@("rule", 500), @("fails", 500), @("reread", 500), @("map", 1000), @("nested", 500), @("list", 500), @("concat", 500), @("concat_rule", 500), @("concat_field", 500), @("concat_held", 500), @("choice", 500), @("second", 500), @("sibling", 500), @("held", 500), @("held_sibling", 500), @("own_field", 500), @("result", 1000), @("held_read", 500), @("shared", 500))) {
        $n++; $got = @(& cmd /c "`"$T\c$ty.exe`" $($m[0]) 2>&1" | ForEach-Object { "$_" }) -join " "
        $good = if ($m[0] -in "shared", "concat_held", "held_read") { $got.StartsWith("500 copies: lists=500 ") } else { $got -ceq "$($m[1]) copies: lists=0 items=0 maps=0 entries=0 records=0" }
        if (-not $good) { Write-Host "FAIL inplace $($m[0]) (HUA_TYPED=$ty): $got"; $fail = 1 }
    }
    Remove-Item Env:HUA_COPY_STATS
}
$env:HUA_TYPED = $savedTyped
if ($fail -eq 0) { Write-Host "inplace (Windows): ok ($n checks)" }
exit $fail
