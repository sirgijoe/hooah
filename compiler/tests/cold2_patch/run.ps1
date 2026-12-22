# Cold review 2, A8. Windows twin of patch.sh.
$ErrorActionPreference = "Continue"
$root = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))
Set-Location -LiteralPath $root
$T = Join-Path $env:TEMP ("cold2p_" + [guid]::NewGuid().ToString("N")); New-Item -ItemType Directory -Path $T | Out-Null
$script:fail = 0; $script:out = ""
$m = Join-Path $T "m.hua"
$body = ">> up(double(2)) == 8`nrule up(x Int) Int`n    x * 2`nend`n`n>> double(1) == 2`nrule double(x Int) Int`n    x * 2`nend`n`n>> none() == 1`nrule none() Int`n    1`nend`n`n>> say(io.fake_out()) == 1`nrule say(o io.Out) Int`n    1`nend`n"
function Patch($line) { [IO.File]::WriteAllText($m, $body); $script:out = (& cmd /c ".\hua.cmd patch `"$m`" $line 2>&1" | ForEach-Object { "$_" }) -join "`n" }
function Has($label, $text) { if (-not $script:out.Contains($text)) { Write-Output "FAIL cold2 patch: ${label}: no ``$text`` in: $($script:out -replace "`r?`n", '|')"; $script:fail = 1 } }
Patch 'double --line "x * 2" "x + x"'; Has "fuzzed counts" 'fuzz double(x Int): 11 cases'
Patch 'none --line "1" "2 - 1"'; Has "no params" 'fuzz none(): skipped (no parameters)'
Patch 'say --line "1" "2 - 1"'; Has "capability" 'fuzz say(o io.Out): skipped (`o io.Out` is a capability)'
Patch 'double --line "x * 2" "x + x" --no-fuzz'; Has "--no-fuzz" 'fuzz double(x Int): skipped (--no-fuzz)'
Patch 'double --line "x * 2" "x + x" --no-test'; Has "--no-test" 'fuzz double(x Int): skipped (--no-test)'
Patch 'double --line "x * 2" "x * 3"'; Has "rejected" 'PATCH REJECTED'; Has "long form >> line" '>> up(double(2)) == 8'; Has "second failure" '>> double(1) == 2'
Remove-Item -Recurse -Force -LiteralPath $T -ErrorAction SilentlyContinue
if ($script:fail -eq 0) { Write-Output "PASS cold2 patch"; exit 0 }
exit 1
