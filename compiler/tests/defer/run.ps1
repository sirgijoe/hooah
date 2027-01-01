# L1 (Dec 2026): Windows twin of run.sh for `defer` and the leak warning, run as `cmd /c "hua.cmd ... 2>&1"` like tools/run_manifest.ps1.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$Hua = Join-Path $Root "hua.cmd"
$D = Join-Path $Root "compiler\tests\defer"
$T = Join-Path $Root "build\defer_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force }
New-Item -ItemType Directory -Force "$T\p" | Out-Null
$fail = 0; $n = 0
$utf8 = New-Object System.Text.UTF8Encoding($false)
function Put($f, [string]$s) { [System.IO.File]::WriteAllText($f, $s.Replace("`r`n", "`n"), $utf8) }
function Hua([string]$line) { $script:out = @(& cmd /c "`"$Hua`" $line 2>&1" | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE; $script:all = $script:out -join "`n" }
function Ok($good, $what) { $script:n++; if (-not $good) { Write-Host "FAIL defer (Windows): ${what}: exit $($script:rc): $((($script:out) | Select-Object -First 6) -join ' | ')"; $script:fail = 1 } }

# the warnings, word for word
Hua "check --strict `"$D\warn.hua`""
$w = @($out | Where-Object { $_.Contains(": warning: ") }) -join "`n"
Ok ($rc -eq 1 -and $w -ceq ([System.IO.File]::ReadAllText("$D\warn.golden").Replace("`r", "").TrimEnd("`n"))) "warn.hua against warn.golden"
Hua "check --strict `"$D\fail_warn.hua`""
$w = @($out | Where-Object { $_.Contains(": warning: ") }) -join "`n"
Ok ($rc -eq 1 -and $w -ceq ([System.IO.File]::ReadAllText("$D\fail_warn.golden").Replace("`r", "").TrimEnd("`n"))) "fail_warn.hua against fail_warn.golden"
Hua "check --strict `"$D\kinds_leak.hua`""
Ok (@($out | Where-Object { $_.Contains("is still open when") }).Count -eq 8) "kinds_leak.hua: want 8 leak warnings"
foreach ($f in @("quiet", "kinds", "edges", "fail_ok")) { Hua "check --strict `"$D\$f.hua`""; Ok ($rc -eq 0 -and -not $all.Contains("warning")) "$f.hua --strict" }

# 200 examples that open one handle and fault, then one that opens many: the test harness closed what each fault left open
function Harness($name, $ty, $open, $make, $body, $want) {
    $s = "rule bad(h $ty, i Int) Int`n    id = $open`n    xs = [1]`n    xs[i] + id`nend`n`n" + (">> bad($make, 5) == 0`n" * 200)
    $s += "rule many(h $ty) Int`n$body`nend`n`n>> many($make) == $want`nrule done() Bool`n    true`nend`n"
    Put "$T\$name.hua" $s
    Hua "test `"$T\$name.hua`""
    Ok ($all.Contains("201 examples: 1 passed, 200 failed")) "faulting examples ($name)"
}
function Loop($k, $open) { "    good = 0`n    each i from 0..$k`n        id = $open`n        if id > 0`n            good += 1`n        end`n    end`n    good" }
# the place of an id in its table: it goes on from where the faulting examples left it when they leave handles open
function Top($k, $open) { "    top = 0`n    each i from 0..$k`n        id = $open`n        top = id % 1048576`n    end`n    top" }
Harness "reader" "fs.Files" 'h.open("f").or(0)' 'fs.fake({"f": "x"})' "    top = 0`n    each i from 0..30`n        id = h.open(`"f`").or(0)`n        top = id % 1048576`n    end`n    top" 30
Harness "writer" "fs.Files" 'h.open_write("f").or(0)' 'fs.fake({})' "    top = 0`n    each i from 0..30`n        id = h.open_write(`"f`").or(0)`n        top = id % 1048576`n    end`n    top" 30
Harness "socket" "net.Net" 'h.listen("127.0.0.1:0").or(0)' 'net.fake()' (Top 30 'h.listen("127.0.0.1:0").or(0)') 30
Harness "program" "proc.Runner" 'h.start("x", [], "")' 'proc.fake({"x": "y"})' (Top 30 'h.start("x", [], "")') 30
Harness "job" "jobs.Runner" 'h.copy("a", "b")' 'jobs.fake({"a": ["x"]})' (Top 30 'h.copy("a", "b")') 30
Harness "window" "ui.Ui" 'h.win_open("w", 10, 10)' 'ui.fake([0, 0, 800, 600])' (Loop 8 'h.win_open("w", 10, 10)') 8
Harness "stream" "http.Client" 'h.stream("GET", "http://x/a", "", {})' 'http.fake({"http://x/a": "b"})' (Top 30 'h.stream("GET", "http://x/a", "", {})') 30

# the same for fuzz cases: 20 faulting cases, fewer than 17 places in use at a time, so a leak shows up as the endless loop (R815)
$fz = ""
foreach ($k in @("a", "b")) { $fz += "rule many_$k(i Int) Int`n    r = proc.fake({`"x`": `"y`"})`n    id = r.start(`"x`", [], `"`")`n    if id % 1048576 > 16`n        while true`n            _ = i + 1`n        end`n    end`n    xs = [1]`n    xs[i] + 0 * id`nend`n`n>> many_$k(0) == 1`n" }
Put "$T\fuzz.hua" ($fz + "rule done() Bool`n    true`nend`n")
Hua "test --fuzz `"$T\fuzz.hua`""
Ok ($all.Contains("fault[R803]") -and -not $all.Contains("R815")) "faulting fuzz cases"

# a fault and sys.exit run no deferred call
Put "$T\stop.hua" "rule boom(xs [Int], i Int) Int`n    xs[i]`nend`n`nrule main(sys)`n    defer sys.print(`"deferred`")`n    sys.print(`"start`")`n    if sys.args.len > 0`n        sys.exit(3)`n    end`n    sys.print(boom([1], 4))`nend`n"
Hua "run `"$T\stop.hua`""
Ok ($rc -ne 0 -and $all.Contains("R803") -and -not $all.Contains("deferred")) "a fault runs no deferred call"
Hua "run `"$T\stop.hua`" x"
Ok ($rc -eq 3 -and $all.Contains("start") -and -not $all.Contains("deferred")) "sys.exit runs no deferred call"

# the tools
Copy-Item "$D\names.hua", "$D\exits.hua", "$D\fail_ok.hua", "$D\fail_lib.hua" "$T\p"; Put "$T\p\hua.toml" ""
Hua "impact `"$T\p\names.hua`" defer"; Ok ($all.Contains("IMPACT defer: 4 sites") -and -not $all.Contains("names.hua:29")) "impact does not count the word defer"
Hua "impact `"$T\p\exits.hua`" boom"; Ok ($all.Contains("call in rule failing")) "impact in a deferred call"
Hua "slice `"$T\p\exits.hua`" last_first"; Ok ($all.Contains('defer say(files, "c")') -and $all.Contains("rule say(files fs.Files, word Text)")) "slice"
Hua "outline `"$T\p\exits.hua`""; Ok ($all.Contains("rule last_first(files fs.Files)")) "outline"
Hua "rename `"$T\p\names.hua`" defer later"
$t1 = [System.IO.File]::ReadAllText("$T\p\names.hua"); Ok ($rc -eq 0 -and $t1.Contains('    defer _ = files.remove("a")') -and $t1.Contains("    later(6)")) "rename of a rule called defer"
Hua "rename `"$T\p\exits.hua`" say tell"
$t2 = [System.IO.File]::ReadAllText("$T\p\exits.hua"); Ok ($rc -eq 0 -and $t2.Contains('    defer tell(files, "c")')) "rename inside a deferred call"
Hua "impact `"$T\p\fail_ok.hua`" risky"; Ok ($all.Contains("call in rule order")) "impact in defer _ ="
Hua "slice `"$T\p\fail_ok.hua`" leaves"; Ok ($all.Contains('defer _ = risky(files, "bye")') -and $all.Contains("rule risky(files fs.Files, word Text) Int fails Text")) "slice of defer _ ="
Hua "outline `"$T\p\fail_ok.hua`""; Ok ($all.Contains("rule leaves(files fs.Files, n Int) Int fails Text")) "outline with defer _ ="
Hua "rename `"$T\p\fail_ok.hua`" risky shaky"
$t3 = [System.IO.File]::ReadAllText("$T\p\fail_ok.hua"); Ok ($rc -eq 0 -and $t3.Contains('    defer _ = shaky(files, "bye")') -and $t3.Contains("v = fail_lib.risky(n)?")) "rename inside defer _ ="
Hua "test `"$T\p\fail_ok.hua`""; Ok ($all.Contains("7 examples: 7 passed")) "fail_ok.hua after rename"
Put "$T\new2.txt" "rule leaves(files fs.Files, n Int) Int fails Text`n    defer _ = shaky(files, `"bye`")`n    v = fail_lib.risky(n)?`n    Pass(v + v)`nend`n"
Hua "patch `"$T\p\fail_ok.hua`" leaves --body-file `"$T\new2.txt`" --no-fuzz"; Ok ($rc -eq 0 -and ([System.IO.File]::ReadAllText("$T\p\fail_ok.hua")).Contains("Pass(v + v)")) "patch a rule with defer _ ="
Hua "test `"$T\p\exits.hua`""; Ok ($all.Contains("14 examples: 14 passed")) "exits.hua after rename"
Put "$T\new.txt" "rule last_first(files fs.Files)`n    defer tell(files, `"a`")`n    defer tell(files, `"b`")`n    defer tell(files, `"c`")`n    tell(files, `"end`")`nend`n"
Hua "patch `"$T\p\exits.hua`" last_first --body-file `"$T\new.txt`" --no-fuzz"; Ok ($rc -eq 0) "patch a rule with defer"
Put "$T\p\f.hua" "rule f(files fs.Files)`n  if true`n      defer files.close(1)`n  end`nend`n"
Hua "fmt `"$T\p\f.hua`""; Ok (([System.IO.File]::ReadAllText("$T\p\f.hua")).Contains("`n        defer files.close(1)")) "fmt"
Put "$T\p\g.hua" "rule g(files fs.Files)`n  if true`n      defer _ = files.remove(`"a`")`n      files.close(1)`n  end`nend`n"
Hua "fmt `"$T\p\g.hua`""; Ok (([System.IO.File]::ReadAllText("$T\p\g.hua")).Contains("`n        defer _ = files.remove(`"a`")")) "fmt of defer _ ="
Hua "fm --topic defer"; Ok ($all.Contains("last-first")) "fm --topic defer"
if ($fail -eq 0) { Write-Host "PASS defer (Windows, $n checks)" } else { exit 1 }
