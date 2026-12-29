# Windows twin of run.sh (L6, nested patterns), without the sanitizers: the leak warning, `hua impact` and `hua rename` of a variant inside a pattern.
$ErrorActionPreference = "Continue"
$Root = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))
Set-Location -LiteralPath $Root
$D = "compiler\tests\nested_patterns"
$T = Join-Path $Root "build\nested_win"
if (Test-Path -LiteralPath $T) { Remove-Item -Recurse -Force -LiteralPath $T }
New-Item -ItemType Directory -Force -Path $T | Out-Null
$fail = 0; $n = 0
function Hua { $script:out = @(& cmd /c .\hua.cmd @args 2>&1 | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE }
function Ok($good, $what) { $script:n++; if (-not $good) { Write-Host "FAIL nested_patterns (Windows): ${what}: exit $($script:rc): $((($script:out) | Select-Object -First 6) -join ' | ')"; $script:fail = 1 } }
Hua check "$D\leak.hua"
Ok (@($out | Where-Object { $_ -match 'warning:' }).Count -eq 1 -and ($out -join "`n").Contains('line 16: warning: the reader from `files.open`')) "leak.hua warns once"
Copy-Item "$D\mods\*.hua" $T
Hua impact "$T\app.hua" Happy
Ok (($out -join "`n").Contains("app.hua:38 match in rule h")) "impact Happy"
Hua rename "$T\app.hua" Happy Glad
Ok ($rc -eq 0 -and @(Get-Content "$T\app.hua") -contains '        Pass(Glad) => "happy"') "rename Happy"
Hua rename "$T\lib.hua" Cold Icy
$a = @(Get-Content "$T\app.hua")
Ok ($rc -eq 0 -and $a -contains '        Pass(Hold(lib.Icy(2))) => "two"' -and $a -contains '        Hold(lib.Box(lib.Icy(k), m)) => k + m') "rename Cold"
Hua test "$T\app.hua"
Ok ($rc -eq 0) "the renamed program"
Remove-Item -Recurse -Force -LiteralPath $T
if ($fail -eq 0) { Write-Host "PASS nested_patterns ($n checks)" }
exit $fail
