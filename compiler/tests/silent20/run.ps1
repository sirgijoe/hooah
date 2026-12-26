# Group 20 (Dec 2026): the launcher items of run.sh (L1-L8) for hua.ps1. Written on Linux; first Windows run PASS Dec 20 2026 (tools\run_winsuites.ps1).
# An unknown flag or an extra file is exit 2 with the usage line; build takes -o and -OutExe the same way; pin/trust take one folder; run hands every word after the file to the program.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$Hua = Join-Path $Root "hua.ps1"
$T = Join-Path ([System.IO.Path]::GetTempPath()) ("silent20." + [guid]::NewGuid().ToString("N")); New-Item -ItemType Directory -Force -Path $T | Out-Null
$fail = 0
function Bad($m) { Write-Host "FAIL silent20 (Windows): $m"; $script:fail = 1 }
function Hua { $script:out = @(& powershell -NoProfile -ExecutionPolicy Bypass -File $Hua @args 2>&1 | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE }
function Usage2($label, $text) {   # the last Hua call: exit 2, its output holds $text and a `usage: hua` line
    $j = $script:out -join "`n"
    if ($script:rc -ne 2 -or -not $j.Contains($text) -or -not ($j -match '(?m)^usage: hua ')) { Bad "$label (rc $($script:rc)): $($script:out -join ' | ')" }
}
$ok = Join-Path $T "ok.hua"; $badf = Join-Path $T "bad.hua"; $argsf = Join-Path $T "args.hua"; $plug = Join-Path $T "plug"
$utf8 = New-Object System.Text.UTF8Encoding($false)
[System.IO.File]::WriteAllText($ok, "rule add(a Int, b Int) Int`n    return a + b`nend`n>> add(1, 2) == 3`n`nrule main(sys)`n    sys.print(add(1, 2))`nend`n", $utf8)
[System.IO.File]::WriteAllText($badf, "rule main(sys)`n    sys.print(nope)`nend`n", $utf8)
[System.IO.File]::WriteAllText($argsf, "rule main(sys)`n    sys.print(sys.args.join(`",`"))`nend`n", $utf8)
New-Item -ItemType Directory -Force -Path $plug | Out-Null
try {
    Hua check $ok $badf; Usage2 "L1 check a b" "is an extra argument"
    Hua test $ok $badf; Usage2 "L1 test a b" "is an extra argument"
    Hua build $ok $badf; Usage2 "L1 build a b" "is an extra argument"
    Hua check $ok "--" $badf; Usage2 "L1 check a -- b" "is an extra argument"
    Hua check $ok --strict --zzz; Usage2 "L2 check --strict --zzz" 'hua check: unknown flag `--zzz`'   # group 24: `--strict` is a check flag now (D4); `--json` would go to the Astra front end here
    Hua test $ok --fuz; Usage2 "L2 test --fuz" 'hua test: unknown flag `--fuz`'
    Hua check $ok -o (Join-Path $T "zzz"); Usage2 "L2 check -o" 'hua check: unknown flag `-o`'
    Hua build $ok --o (Join-Path $T "zzz"); Usage2 "L2 build --o" 'hua build: unknown flag `--o`'
    Hua build $ok --timings; Usage2 "L2 build --timings" 'hua build: unknown flag `--timings`'
    Hua check $ok --allow-slow; Usage2 "L3 check --allow-slow" '`--allow-slow` is only for `test --fuzz` and `patch`'
    Hua test $T --fuzz; Usage2 "L3 test <folder> --fuzz" '`--fuzz` takes a file, not a folder'
    Hua test $ok --recursive; Usage2 "L3 test file --recursive" '`--recursive` is for a folder'
    Hua build $ok -o; Usage2 "L3 build -o without a name" 'hua build: -o needs a file name'
    Hua pin $plug extra; Usage2 "L4 pin extra" '`extra` is an extra argument'
    Hua trust $plug extra; Usage2 "L4 trust extra" '`extra` is an extra argument'
    Hua check -v $ok --timings; if ($rc -ne 0 -or -not (($out -join "`n") -match 'checked cleanly')) { Bad "L5 check -v file --timings: $($out -join ' | ')" }
    Hua test -r $T; if ($rc -eq 0 -or -not (($out -join "`n") -match '1 FAIL \(bad\.hua\)')) { Bad "L5 test -r <folder>: $($out -join ' | ')" }
    Hua test $T -v; if ($rc -eq 0 -or -not (($out -join "`n") -match '1 FAIL \(bad\.hua\)')) { Bad "L5 test <folder> -v: $($out -join ' | ')" }
    $b1 = Join-Path $T "b1.exe"; Hua build $ok -OutExe $b1; if ($rc -ne 0 -or -not (Test-Path -LiteralPath $b1)) { Bad "L6 build -OutExe: $($out -join ' | ')" }
    $b2 = Join-Path $T "b2.exe"; Hua build -v $ok -o $b2; if ($rc -ne 0 -or -not (Test-Path -LiteralPath $b2)) { Bad "L6 build -v file -o: $($out -join ' | ')" }
    Hua run $argsf -o x -v; if ($rc -ne 0 -or ($out -join "`n").Trim() -ne "-o,x,-v") { Bad "L7 run file -o x -v: $($out -join ' | ')" }
    Hua pin $plug; if ($rc -ne 1) { Bad "L8 pin <folder> (rc $rc): $($out -join ' | ')" }
} finally { Remove-Item -LiteralPath $T -Recurse -Force -ErrorAction SilentlyContinue }
if ($fail -eq 0) { Write-Host "PASS silent20 (Windows)" }
exit $fail
