# L4 (Dec 2026): Windows twin of run.sh for `each` over a rule value (the sanitizer runs are only in run.sh), run as `cmd /c "hua.cmd ... 2>&1"`.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$Hua = Join-Path $Root "hua.cmd"
$D = Join-Path $Root "compiler\tests\eachrule"
$T = Join-Path $Root "build\eachrule_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force }
New-Item -ItemType Directory -Force "$T\p" | Out-Null
$fail = 0; $n = 0
$utf8 = New-Object System.Text.UTF8Encoding($false)
function Put($f, [string]$s) { [System.IO.File]::WriteAllText($f, $s.Replace("`r`n", "`n"), $utf8) }
function Hua([string]$line) { $script:out = @(& cmd /c "`"$Hua`" $line 2>&1" | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE; $script:all = $script:out -join "`n" }
function Ok($good, $what) { $script:n++; if (-not $good) { Write-Host "FAIL eachrule (Windows): ${what}: exit $($script:rc): $((($script:out) | Select-Object -First 6) -join ' | ')"; $script:fail = 1 } }

Hua "run `"$D\values.hua`""; Ok ($rc -eq 0 -and $out[-1] -ceq "two") "run values.hua"
foreach ($v in "HUA_TYPED=0", "HUA_SPLIT=0", "HUA_VERIFY=1") {
    $k, $x = $v.Split("="); [Environment]::SetEnvironmentVariable($k, $x)
    Hua "test `"$D\values.hua`""; Ok ($rc -eq 0 -and $all.Contains("18 examples: 18 passed, 0 failed")) "values.hua with $v"
    [Environment]::SetEnvironmentVariable($k, $null)
}
Hua "run `"$D\fault.hua`""; Ok ($all.Contains("R803") -and $all.Contains("walk (line 13)")) "a fault in the loop"
Put "$T\f2.hua" ([System.IO.File]::ReadAllText("$D\fault.hua").Replace("xs[1]", "xs[7]"))
Hua "run `"$T\f2.hua`""; Ok ($all.Contains("R803") -and $all.Contains("walk (line 9)")) "a fault in the source"

Copy-Item "$D\values.hua", "$D\kit.hua" "$T\p"; Put "$T\p\hua.toml" ""
$A = "$T\p\values.hua"
Hua "impact `"$A`" none"; Ok ($all.Contains("IMPACT none: 2 sites")) "impact of a rule used as a source"
Hua "rename `"$A`" none blank"; Ok ($rc -eq 0) "rename a rule used as a source"
Hua "rename `"$A`" Reader.next_line more"; Ok ($rc -eq 0) "rename a field used as a source"
$s = [System.IO.File]::ReadAllText($A)
Ok ($s.Contains("    each _ from blank") -and $s.Contains("    each line from r.more?")) "the renamed file"
Hua "test `"$A`""; Ok ($all.Contains("18 examples: 18 passed, 0 failed")) "after the renames"
Copy-Item "$D\values.hua" "$T\p\f.hua"; $f0 = [System.IO.File]::ReadAllText("$T\p\f.hua")
Hua "fmt `"$T\p\f.hua`""; Ok ([System.IO.File]::ReadAllText("$T\p\f.hua") -ceq $f0) "fmt leaves values.hua as it is"
Hua "fm --topic iterator"; Ok ($all.Contains("each x from f?")) "fm --topic iterator"

if ($fail -eq 0) { Write-Host "PASS eachrule ($n checks)" }
exit $fail
