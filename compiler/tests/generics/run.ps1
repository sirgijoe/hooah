# Monomorphized generic rules + regression tests (Fable findings 1-4): Windows test suite.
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
Ok ($rc -eq 0 -and $all.Contains("21 examples: 21 passed, 0 failed")) "test app.hua"

Hua "run `"$D\app.hua`""
Ok ($rc -eq 0 -and $out[-1] -ceq "100 8 hi-hi 6 18") "run app.hua (cross-module helper=6, private+transitive=18)"

Hua "outline `"$D\app.hua`""
Ok ($rc -eq 0 -and $all.Contains("rule id<T>(x T) T")) "outline shows <T> on generic rule"

# Cross-module generic rule when caller has NO helper of its own
Copy-Item "$D\gutil.hua", "$D\gsub.hua" "$T\"
Put "$T\no_helper.hua" "use gutil`nrule main(sys)`n    sys.print(f`"{gutil.wrap_helper(1, 3)} {gutil.wrap_private(1, 4)}`")`nend`n"
Hua "run `"$T\no_helper.hua`""
Ok ($rc -eq 0 -and $out[-1] -ceq "6 18") "cross-module generic (public + private + transitive use) without caller helper"

# Finding 3: less-than + greater-than before ( must not parse as generic call
Put "$T\less_than.hua" "rule both(x Bool, y Bool) Bool`n    x and y`nend`nrule main(sys)`n    a = 1`n    b = 2`n    sys.print(f`"{both(a < b, b > (a + 0))}`")`nend`n"
Hua "run `"$T\less_than.hua`""
Ok ($rc -eq 0 -and $out[-1] -ceq "true") "both(a < b, b > (a + 0)) compiles and runs"

# Finding 1: JSON choice parsing 60x repeat (no pointer-keyed cache corruption)
Put "$T\json_choice.hua" "use json`nchoice Color`n    Red`n    Blu`n    Grn`nend`nrule main(sys)`n    r = json.parse<[Color]>(`"[`\`"Red`\`",`\`"Blu`\`",`\`"Grn`\`",`\`"Blu`\`"]`")`n    when r`n        Pass(cs) => sys.print(Text(cs))`n        Fail(e) => sys.print(Text(e))`n    end`nend`n"
Hua "build `"$T\json_choice.hua`" -o `"$T\json_choice.exe`""
Ok ($rc -eq 0) "build json_choice.exe"
$bad_runs = 0
for ($i = 0; $i -lt 60; $i++) {
    $res = (& "$T\json_choice.exe" | Out-String).Trim()
    if ($res -cne "[Red, Blu, Grn, Blu]") { $bad_runs++ }
}
Ok ($bad_runs -eq 0) "json choice 60/60 runs exact ($bad_runs bad)"

Put "$T\bad_conflict.hua" "rule same<T>(a T, b T) T`n    a`nend`nrule main(sys)`n    _ = same(1, `"a`")`nend`n"
Hua "check `"$T\bad_conflict.hua`""
Ok ($rc -ne 0 -and $all.Contains("cannot be both")) "conflicting inferred type parameter"

Put "$T\bad_body.hua" "rule inc<T>(x T) T`n    x + 1`nend`nrule main(sys)`n    _ = inc(`"oops`")`nend`n"
Hua "check `"$T\bad_body.hua`""
Ok ($rc -ne 0 -and $all.Contains("generic instantiation")) "invalid op in instantiated generic body names instantiation"

Put "$T\bad_shadow.hua" "rule g<Int>(x Int) Int`n    x`nend`nrule main(sys)`n    _ = g(1)`nend`n"
Hua "check `"$T\bad_shadow.hua`""
Ok ($rc -ne 0 -and $all.Contains("shadows an existing type")) "type parameter cannot shadow Int"

Put "$T\bad_polyrec.hua" "rule deep<T>(x T, n Int) Int`n    if n <= 0`n        return 0`n    end`n    deep([x], n - 1)`nend`nrule main(sys)`n    _ = deep(1, 5)`nend`n"
Hua "check `"$T\bad_polyrec.hua`""
Ok ($rc -ne 0 -and $all.Contains("maximum type nesting depth")) "polymorphic recursion errors fast instead of hanging"

Hua "fm --topic generics"
Ok ($rc -eq 0 -and $all.Contains("rule first<T>(xs [T]) T?")) "fm --topic generics"

# verify mode reads the shapes and types by name: a module's `Item` and the caller's `Item` are two
$env:HUA_VERIFY = "1"
foreach ($f in "generic_mods\clash", "generics\inline", "generic_data\type_positions") {
    Hua "test `"$Root\compiler\tests\$f.hua`""
    Ok ($rc -eq 0 -and -not ($all -match "unverified|R816")) "HUA_VERIFY=1 test $f.hua"
}
Remove-Item Env:\HUA_VERIFY

# 100,000 nested types are an error, not a crash
Put "$T\deep.hua" ("data Box<T>`n    v T`nend`n`nrule f(x " + ("Box<" * 100000) + "Int" + (">" * 100000) + ") Int`n    1`nend`n")
Hua "check `"$T\deep.hua`""
Ok ($rc -eq 1 -and $all.Contains("types nested more than 200 deep")) "100000 nested Box< is a depth error"

if ($fail -eq 0) { Write-Host "PASS generics ($n checks)" }
exit $fail
