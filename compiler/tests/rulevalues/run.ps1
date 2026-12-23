# L2 (Dec 2026): Windows twin of run.sh for rules as values (the sanitizer runs are only in run.sh), run as `cmd /c "hua.cmd ... 2>&1"`.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$Hua = Join-Path $Root "hua.cmd"
$D = Join-Path $Root "compiler\tests\rulevalues"
$T = Join-Path $Root "build\rulevalues_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force }
New-Item -ItemType Directory -Force "$T\p" | Out-Null
$fail = 0; $n = 0
$utf8 = New-Object System.Text.UTF8Encoding($false)
function Put($f, [string]$s) { [System.IO.File]::WriteAllText($f, $s.Replace("`r`n", "`n"), $utf8) }
function Hua([string]$line) { $script:out = @(& cmd /c "`"$Hua`" $line 2>&1" | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE; $script:all = $script:out -join "`n" }
function Ok($good, $what) { $script:n++; if (-not $good) { Write-Host "FAIL rulevalues (Windows): ${what}: exit $($script:rc): $((($script:out) | Select-Object -First 6) -join ' | ')"; $script:fail = 1 } }

Hua "run `"$D\values.hua`""
Ok ($rc -eq 0 -and $out[-1] -ceq '8 Button(label: "go", on_press: rule(Int) Int)') "run values.hua"

# the tools show a rule type as it is written
Copy-Item "$D\tools\app.hua", "$D\tools\lib.hua" "$T\p"; Put "$T\p\hua.toml" ""
$A = "$T\p\app.hua"
Hua "outline `"$A`""
Ok ($all.Contains("data Button(label Text, on_press rule(Box, Int) Box, spare (rule(Text) Int fails Text)?)") -and $all.Contains("rule pick(big Bool) rule(Box, Int) Box") -and $all.Contains("rule spread(f rule(Int) Int, g rule(Int, rule(Int) Int) Int) Int") -and -not $all.Contains("rule(=")) "outline"
Hua "context `"$A`" press"; Ok ($all.Contains("    on_press rule(Box, Int) Box") -and $all.Contains("data Box  //") -and -not $all.Contains("rule(=")) "context"
Hua "slice `"$A`" pick"; Ok ($all.Contains("rule grow(b Box, n Int) Box")) "slice lists a rule used as a value"
Hua "impact `"$A`" grow"; Ok ($all.Contains("IMPACT grow: 5 sites") -and $all.Contains("in rule pick")) "impact of a rule used as a value"
Hua "impact `"$A`" Box"; Ok ($all.Contains("type in data Button") -and $all.Contains("type in rule pick") -and $all.Contains("type in choice Step")) "impact of a type"
Hua "rename `"$A`" area surface"; Ok ($rc -eq 0) "rename a rule"
Hua "rename `"$A`" Box Rect"; Ok ($rc -eq 0) "rename a type"
Hua "rename `"$A`" Button.on_press act"; Ok ($rc -eq 0) "rename a field"
$s = [System.IO.File]::ReadAllText($A)
Ok ($s.Contains("    act rule(Rect, Int) Rect") -and $s.Contains("    f(b.act(Rect(1, 1), 2))") -and $s.Contains("[Rect(1, 2)].map(surface)") -and -not $s.Contains("Box") -and -not $s.Contains("area")) "the renamed file"
Hua "test `"$A`""; Ok ($all.Contains("4 examples: 4 passed, 0 failed")) "after the renames"
Put "$T\new.txt" "rule press(b Button, f rule(Rect) Int) Int`n    f(b.act(Rect(1, 1), 3))`nend`n"
Hua "patch `"$A`" press --body-file `"$T\new.txt`""; Ok ($rc -ne 0 -and $all.Contains("press(Button(") -and -not $all.Contains("rule(=")) "patch runs the examples"
Put "$T\new.txt" "rule press(b Button, f rule(Rect) Int) Int`n    v = b.act(Rect(1, 1), 2)`n    f(v)`nend`n"
Hua "patch `"$A`" press --body-file `"$T\new.txt`""; Ok ($rc -eq 0) "patch"
Copy-Item "$D\tools\app.hua" "$T\p\f.hua"; $f0 = [System.IO.File]::ReadAllText("$T\p\f.hua")
Hua "fmt `"$T\p\f.hua`""; Ok ([System.IO.File]::ReadAllText("$T\p\f.hua") -ceq $f0) "fmt leaves app.hua as it is"
Hua "fm --topic callback"; Ok ($all.Contains("(rule() Text)?")) "fm --topic callback"

if ($fail -eq 0) { Write-Host "PASS rulevalues ($n checks)" }
exit $fail
