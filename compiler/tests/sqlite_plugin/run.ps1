# Windows: sqlite.open through files.within while a link on the way to the database is swapped (race.hua). Nothing may
# reach the folder outside, and nothing is left behind inside. RACE_MS sets how long it runs.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$Hua = Join-Path $Root "hua.cmd"
$T = Join-Path $Root "build\sqlite_race_win"
$Ms = if ($env:RACE_MS) { [int]$env:RACE_MS } else { 5000 }
$env:HUA_PLUGIN_ROOT = Join-Path $Root "plugins"
if (Test-Path -LiteralPath $T) { & cmd /c "rmdir /s /q `"$T`"" }
New-Item -ItemType Directory -Force "$T\w\in\real\sub", "$T\w\out\sub" | Out-Null
$o = @(& cmd /c "`"$Hua`" build `"$Root\compiler\tests\sqlite_plugin\race.hua`" -OutExe `"$T\race.exe`" 2>&1" | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0) { Write-Output "FAIL sqlite_plugin (Windows): does not build: $($o -join ' | ')"; exit 1 }
& cmd /c "mklink /j `"$T\w\in\d`" `"$T\w\in\real`" >nul"
& cmd /c "mklink /j `"$T\w\in\l`" `"$T\w\out`" >nul"
Push-Location -LiteralPath "$T\w"
$o = @(& cmd /c "`"$T\race.exe`" `"$T\race.exe`" $Ms 2>&1" | ForEach-Object { "$_" })
Pop-Location
$fail = 0
if ($o -cnotcontains "race ran") { Write-Output "FAIL sqlite_plugin (Windows): the race did not run: $($o -join ' | ')"; $fail = 1 }
$out = @(Get-ChildItem -LiteralPath "$T\w\out\sub" -Force)
if ($out.Count -ne 0) { Write-Output "FAIL sqlite_plugin (Windows): outside the folder: $($out.Name -join ' ')"; $fail = 1 }
$left = @(Get-ChildItem -LiteralPath "$T\w\in\real\sub" -Force -Filter ".hua-hold-*")
if ($left.Count -ne 0) { Write-Output "FAIL sqlite_plugin (Windows): $($left.Count) hold file(s) left"; $fail = 1 }
& cmd /c "rmdir /s /q `"$T`""
if ($fail -eq 0) { Write-Output "sqlite_plugin (Windows): race: $($o[0]), 0 outside" }
exit $fail
