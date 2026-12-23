# L3 (Dec 2026): Windows twin of run.sh for inline rules (the sanitizer runs are only in run.sh), run as `cmd /c "hua.cmd ... 2>&1"`.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$Hua = Join-Path $Root "hua.cmd"
$D = Join-Path $Root "compiler\tests\inline"
$T = Join-Path $Root "build\inline_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force }
New-Item -ItemType Directory -Force "$T\p" | Out-Null
$fail = 0; $n = 0
$utf8 = New-Object System.Text.UTF8Encoding($false)
function Put($f, [string]$s) { [System.IO.File]::WriteAllText($f, $s.Replace("`r`n", "`n"), $utf8) }
function Hua([string]$line) { $script:out = @(& cmd /c "`"$Hua`" $line 2>&1" | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE; $script:all = $script:out -join "`n" }
function Ok($good, $what) { $script:n++; if (-not $good) { Write-Host "FAIL inline (Windows): ${what}: exit $($script:rc): $((($script:out) | Select-Object -First 6) -join ' | ')"; $script:fail = 1 } }

Hua "run `"$D\actions.hua`""
Ok ($rc -eq 0 -and $out[-1] -ceq 'Button(label: "go", on_press: action(Int))') "run actions.hua"
Put "$T\flt.hua" "rule go(xs [Int], ys [Int]) [Int]`n    xs.map(i => ys[i])`nend`n`nrule main(sys System)`n    sys.out.print(f`"{go([0, 5], [1])}`")`nend`n"
Hua "run `"$T\flt.hua`""; Ok ($all.Contains("R803") -and $all.Contains("(line 2) <- go")) "a fault inside an inline rule"

# the tools: a parameter of an inline rule is its own name, a rule called in one is a use
Copy-Item "$D\tools\app.hua", "$D\tools\lib.hua" "$T\p"; Put "$T\p\hua.toml" ""
$A = "$T\p\app.hua"
Hua "outline `"$A`""; Ok ($all.Contains("data Button(label Text, on_press action(Item))") -and -not $all.Contains("rule(=")) "outline"
Hua "impact `"$A`" total"; Ok ($all.Contains("IMPACT total: 2 sites")) "impact of a rule named like a parameter of an inline rule"
Hua "impact `"$A`" rate"; Ok ($all.Contains("IMPACT rate: 5 sites") -and $all.Contains("used by 3 rules: picked, adder, button")) "impact"
Hua "slice `"$A`" adder"; Ok ($all.Contains("rule rate(n Int) Int")) "slice lists a rule called in an inline rule"
Hua "rename `"$A`" rate speed"; Ok ($rc -eq 0) "rename a rule"
Hua "rename `"$A`" total grand"; Ok ($rc -eq 0) "rename a rule named like a parameter"
Hua "rename `"$A`" Item.count num"; Ok ($rc -eq 0) "rename a field"
Hua "rename `"$A`" Item Thing"; Ok ($rc -eq 0) "rename a type"
Hua "rename `"$A`" Button.on_press act"; Ok ($rc -eq 0) "rename an action field"
$s = [System.IO.File]::ReadAllText($A)
Ok ($s.Contains("    items.fold(0, (total, it) => total + cost(it))") -and $s.Contains("big = items.keep((it Thing) => cost(it) > lim and speed(it.num) > 0)") -and $s.Contains(".map(x => speed(x) + speed(lim))") -and $s.Contains("    x => speed(x) + k") -and $s.Contains("{[1].map(n => speed(n))}") -and $s.Contains("By(it => it.num == 1)") -and -not $s.Contains("Item") -and -not $s.Contains("on_press")) "the renamed file"
Hua "test `"$A`""; Ok ($all.Contains("5 examples: 5 passed, 0 failed")) "after the renames"
foreach ($f in "tools\app", "arms", "values") {
    Copy-Item "$D\$f.hua" "$T\p\f.hua"; $f0 = [System.IO.File]::ReadAllText("$T\p\f.hua")
    Hua "fmt `"$T\p\f.hua`""; Ok ([System.IO.File]::ReadAllText("$T\p\f.hua") -ceq $f0) "fmt leaves $f.hua as it is"
}
$f0 = [System.IO.File]::ReadAllText("$D\arms.hua"); Put "$T\p\f.hua" ($f0 -replace "(?m)^ +", "")
Hua "fmt `"$T\p\f.hua`""; Ok ([System.IO.File]::ReadAllText("$T\p\f.hua") -ceq $f0.Replace("`r`n", "`n")) "fmt of arms.hua without indents"
Hua "fm --topic lambda"; Ok ($all.Contains("(a, b) => a + b")) "fm --topic lambda"
Hua "fm --topic fold"; Ok ($all.Contains("xs.fold(start, rule)")) "fm --topic fold"

if ($fail -eq 0) { Write-Host "PASS inline ($n checks)" }
exit $fail
