# L5 (Dec 2026): Windows twin of run.sh for `Cell<T>` (the sanitizer runs are only in run.sh), run as `cmd /c "hua.cmd ... 2>&1"`.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$Hua = Join-Path $Root "hua.cmd"
$D = Join-Path $Root "compiler\tests\cell"
$T = Join-Path $Root "build\cell_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force }
New-Item -ItemType Directory -Force "$T\p" | Out-Null
$fail = 0; $n = 0
$utf8 = New-Object System.Text.UTF8Encoding($false)
function Put($f, [string]$s) { [System.IO.File]::WriteAllText($f, $s.Replace("`r`n", "`n"), $utf8) }
function Hua([string]$line) { $script:out = @(& cmd /c "`"$Hua`" $line 2>&1" | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE; $script:all = $script:out -join "`n" }
function Ok($good, $what) { $script:n++; if (-not $good) { Write-Host "FAIL cell (Windows): ${what}: exit $($script:rc): $((($script:out) | Select-Object -First 6) -join ' | ')"; $script:fail = 1 } }

Hua "run `"$D\values.hua`""; Ok ($rc -eq 0 -and $out[-1] -ceq "4999950000 200") "run values.hua"
foreach ($v in "HUA_TYPED=0", "HUA_SPLIT=0", "HUA_VERIFY=1") {
    $k, $x = $v.Split("="); [Environment]::SetEnvironmentVariable($k, $x)
    Hua "test `"$D\values.hua`""; Ok ($rc -eq 0 -and $all.Contains("15 examples: 15 passed, 0 failed")) "values.hua with $v"
    [Environment]::SetEnvironmentVariable($k, $null)
}

Copy-Item "$D\values.hua", "$D\kit.hua" "$T\p"; Put "$T\p\hua.toml" ""
$A = "$T\p\values.hua"
Hua "outline `"$A`""; Ok ($all.Contains("rule next_line(lines [Text], at Cell<Int>, seen Cell<[Text]>) Text?")) "outline shows the type as written"
Hua "impact `"$A`" bump"; Ok ($all.Contains("IMPACT bump: 4 sites")) "impact of a rule that takes a Cell"
Hua "rename `"$A`" Reader.seen lines_read"; Ok ([System.IO.File]::ReadAllText($A).Contains("    if r.lines_read.get != ")) "rename a field that holds a Cell"
Hua "test `"$A`""; Ok ($all.Contains("15 examples: 15 passed, 0 failed")) "after the rename"
Copy-Item "$D\values.hua" "$T\p\f.hua"; $f0 = [System.IO.File]::ReadAllText("$T\p\f.hua")
Hua "fmt `"$T\p\f.hua`""; Ok ([System.IO.File]::ReadAllText("$T\p\f.hua") -ceq $f0) "fmt leaves values.hua as it is"
Hua "check `"$D\unused.hua`""; Ok ($all.Contains("line 4: warning: ``c.get`` computes a value") -and $all.Contains("line 5: warning: ``Cell(..)`` builds a value") -and -not $all.Contains("line 6")) "reads and cells on their own line"
Hua "fm --topic state"; Ok ($all.Contains("makes a ``Cell<T>``")) "fm --topic state"

if ($fail -eq 0) { Write-Host "PASS cell ($n checks)" }
exit $fail
