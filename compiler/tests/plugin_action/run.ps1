# The `needs` word `action`: what `hua trust` says about a native plugin that lists it. Windows twin of run.sh.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$Hua = Join-Path $Root "hua.cmd"; $D = Join-Path $Root "compiler\tests\plugin_action"; $T = Join-Path $Root "build\plugin_action_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force }
New-Item -ItemType Directory -Force $T | Out-Null
$want = 'note: `actnat` asks to be handed actions (its Hooah code can then use whatever your program puts in one; its C code is never handed one) (`action` in its needs).'
$old = $env:HUA_PLUGIN_ROOT; $fail = 0
try {
    $env:HUA_PLUGIN_ROOT = $T
    $out = @(& cmd /c "`"$Hua`" trust `"$D\native\plugins\actnat`" 2>&1" | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0 -or $out -cnotcontains $want) { Write-Host "FAIL plugin_action (Windows): hua trust says: $($out -join ' | ')"; $fail = 1 }
    $env:HUA_PLUGIN_ROOT = Join-Path $Root "plugins"
    $out = @(& cmd /c "`"$Hua`" run `"$D\with_word.hua`" 2>&1" | ForEach-Object { "$_" })
    if (@($out | Where-Object { $_ -eq "said by the plugin" }).Count -ne 2) { Write-Host "FAIL plugin_action (Windows): the action did not run twice: $($out -join ' | ')"; $fail = 1 }
} finally { $env:HUA_PLUGIN_ROOT = $old }
if ($fail -eq 0) { Write-Host "PASS plugin_action (Windows) (2 checks)" }
exit $fail
