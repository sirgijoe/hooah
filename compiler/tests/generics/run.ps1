# Monomorphized generic rules: Windows test suite, run as `cmd /c "hua.cmd ... 2>&1"`.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$Hua = Join-Path $Root "hua.cmd"
$D = Join-Path $Root "compiler\tests\generics"
$T = Join-Path $Root "build\generics_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force }
New-Item -ItemType Directory -Force $T | Out-Null
$fail = 0; $n = 0
$utf8 = New-Object System.Text.UTF8Encoding($false)
function Put($f, [string]$s) { [System.IO.File]::WriteAllText($f, $s.Replace("`r`n", "`n"), $utf8) }
function Hua([string]$line) { $script:out = @(& cmd /c "`"$Hua`" $line 2>&1" | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE; $script:all = $script:out -join "`n" }
function Ok($good, $what) { $script:n++; if (-not $good) { Write-Host "FAIL generics (Windows): ${what}: exit $($script:rc): $((($script:out) | Select-Object -First 6) -join ' | ')"; $script:fail = 1 } }

Hua "test `"$D\app.hua`""
Ok ($rc -eq 0 -and $all.Contains("17 examples: 17 passed, 0 failed")) "test app.hua"

Hua "run `"$D\app.hua`""
Ok ($rc -eq 0 -and $out[-1] -ceq "100 8 hi-hi") "run app.hua"

Put "$T\bad_conflict.hua" "rule same<T>(a T, b T) T`n    a`nend`nrule main(sys)`n    _ = same(1, `"a`")`nend`n"
Hua "check `"$T\bad_conflict.hua`""
Ok ($rc -ne 0 -and $all.Contains("cannot be both")) "conflicting inferred type parameter"

Put "$T\bad_explicit.hua" "rule id<T>(x T) T`n    x`nend`nrule main(sys)`n    _ = id<Int>(`"bad`")`nend`n"
Hua "check `"$T\bad_explicit.hua`""
Ok ($rc -ne 0 -and $all.Contains("expects Int, found Text")) "explicit type arg mismatch"

Put "$T\bad_body.hua" "rule inc<T>(x T) T`n    x + 1`nend`nrule main(sys)`n    _ = inc(`"oops`")`nend`n"
Hua "check `"$T\bad_body.hua`""
Ok ($rc -ne 0) "invalid op in instantiated generic body"

Put "$T\bad_arity.hua" "rule pair<A, B>(a A, b B) A`n    _ = b`n    a`nend`nrule main(sys)`n    _ = pair<Int>(1, 2)`nend`n"
Hua "check `"$T\bad_arity.hua`""
Ok ($rc -ne 0 -and $all.Contains("expects 2 type arg")) "explicit type arg arity mismatch"

Hua "fm --topic generics"
Ok ($rc -eq 0 -and $all.Contains("rule first<T>(xs [T]) T?")) "fm --topic generics"

if ($fail -eq 0) { Write-Host "PASS generics ($n checks)" }
exit $fail
