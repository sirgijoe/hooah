# Cold review 2, discovery commands (A4, A5, B3, B5). Windows twin of run.sh.
$ErrorActionPreference = "Continue"
$root = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))
Set-Location -LiteralPath $root
$T = Join-Path $env:TEMP ("cold2_" + [guid]::NewGuid().ToString("N")); New-Item -ItemType Directory -Path $T | Out-Null
$script:fail = 0; $script:out = ""
function Bad($m) { Write-Output "FAIL cold2: $m"; $script:fail = 1 }
function Has($label, $text) { if (-not $script:out.Contains($text)) { Bad "${label}: no ``$text`` in: $($script:out -replace "`r?`n", '|')" } }
function Run($want, $label, $line) {
    $script:out = (& cmd /c ".\hua.cmd $line 2>&1" | ForEach-Object { "$_" }) -join "`n"
    if ($LASTEXITCODE -ne $want) { Bad "${label}: exit $LASTEXITCODE, want $want" }
}
function Put($name, $text) { [IO.File]::WriteAllText((Join-Path $T $name), $text) ; Join-Path $T $name }
Run 0 "A4 fm --for methods" 'fm --for "split words trim"'; Has "A4 text chunk" 'Text helpers:'
Run 3 "A4 fm --for no match" 'fm --for "qqqq zzzz"'; Has "A4 says so" 'no topic matched'
Run 0 "A5 builtins" 'fm --builtins'; Has "A5 overload" '`proc.fake(routes, codes)`'
$d = Put "d.hua" "use http`n`n>> f(http.fake({`"u`": `"x`"})) == 1`nrule f(c http.Client) Int`n    1`nend`n`nrule g(e http.Error) Int`n    2`nend`n"
Run 0 "A5 deps" "deps `"$d`""; Has "A5 deps types" 'Client, Error, fake'
$i = Put "i.hua" "data Order`n    customer Text`nend`n`nrule main(sys)`n    o = Order(`"a`")`n    sys.print(o.customer)`nend`n"
Run 3 "B3 bare field" "impact `"$i`" customer"; $bare = $script:out
Run 3 "B3 qualified field" "impact `"$i`" Order.customer"; if ($script:out -ne $bare) { Bad "B3 qualified differs: $($script:out)" }
$ok = Put "ok.hua" "rule main(sys)`n    sys.print(`"ok`")`nend`n"
Run 2 "B5 check typo" "check `"$ok`" --strcit"; Has "B5 check hint" 'did you mean `--strict`?'
Run 2 "B5 test typo" "test `"$ok`" --fuz"; Has "B5 test hint" 'did you mean `--fuzz`?'
Run 2 "B5 bare fm" 'fm'; Has "B5 fm usage" '--for'; Has "B5 fm usage" '--builtins'; Has "B5 fm usage" '--with-core'
$lc = Join-Path $T "label.c"
& .\bin\hua.exe build compiler\tests\cold2\label.hua $lc | Out-Null; if ($LASTEXITCODE -ne 0) { Bad "B7 build failed" }
if (Select-String -LiteralPath $lc -Pattern '^  _tco_top:;' -Quiet) { Bad "B7 a label with no goto in generated C" }
Remove-Item -Recurse -Force -LiteralPath $T -ErrorAction SilentlyContinue
& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "..\cold2_patch\run.ps1"); if ($LASTEXITCODE -ne 0) { $script:fail = 1 }
if ($script:fail -eq 0) { Write-Output "PASS cold2"; exit 0 }
exit 1
