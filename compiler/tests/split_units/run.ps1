# Split C for `hua test` / `hua run` (hua.ps1): every module is its own C unit, compiled once per text and cached;
# editing one module (a rule body or an example) rebuilds exactly that unit; a failing example in a module other
# than the entry still fails the run and names its module; HUA_SPLIT=0 (one C file) gives the same results and caches nothing.
$ErrorActionPreference = "Continue"
$root = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)))
$hua = Join-Path $root "hua.ps1"
$T = Join-Path ([System.IO.Path]::GetTempPath()) ("split_units." + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force -Path $T | Out-Null
$origCache = $env:HUA_UNIT_CACHE
$origSplit = $env:HUA_SPLIT
$outFile = Join-Path $T "out.txt"

function Fail-Suite([string]$msg) {
    Write-Output "FAIL split_units: $msg"
    if (Test-Path -LiteralPath $outFile) {
        Get-Content -LiteralPath $outFile | ForEach-Object { Write-Output "  | $_" }
    }
    if ($null -ne $origCache) { $env:HUA_UNIT_CACHE = $origCache } else { Remove-Item Env:HUA_UNIT_CACHE -ErrorAction SilentlyContinue }
    if ($null -ne $origSplit) { $env:HUA_SPLIT = $origSplit } else { Remove-Item Env:HUA_SPLIT -ErrorAction SilentlyContinue }
    Remove-Item -Recurse -Force -LiteralPath $T -ErrorAction SilentlyContinue
    exit 1
}

function Count-Objs {
    $c = Join-Path $T "cache"
    if (-not (Test-Path -LiteralPath $c)) { return 0 }
    return @(Get-ChildItem -LiteralPath $c -Recurse -File | Where-Object { $_.Extension -eq ".obj" -or $_.Extension -eq ".o" }).Count
}

function Run-Test {
    $o = & powershell -NoProfile -ExecutionPolicy Bypass -File $hua test (Join-Path $T "su_entry.hua") 2>&1 | ForEach-Object { "$_" }
    $rc = $LASTEXITCODE
    $o | Set-Content -LiteralPath $outFile -Encoding UTF8
    return $rc
}

try {
    Copy-Item (Join-Path $root "compiler\tests\split_units\su_*.hua") $T -Force
    $env:HUA_UNIT_CACHE = Join-Path $T "cache"
    Remove-Item Env:HUA_SPLIT -ErrorAction SilentlyContinue

    if ((Run-Test) -ne 0) { Fail-Suite "cold run failed" }
    $out = Get-Content -Raw -LiteralPath $outFile
    if ($out -notmatch "10 examples: 10 passed, 0 failed") { Fail-Suite "cold run summary" }
    $c1 = Count-Objs
    if ($c1 -ne 4) { Fail-Suite "cold run cached $c1 units, want 4 (main + 3 modules)" }

    if ((Run-Test) -ne 0) { Fail-Suite "warm run failed" }
    if ((Count-Objs) -ne $c1) { Fail-Suite "warm run with nothing changed compiled $((Count-Objs) - $c1) unit(s), want 0" }

    $shapes = Join-Path $T "su_shapes.hua"
    (Get-Content -Raw -LiteralPath $shapes).Replace("b.w * b.h", "b.h * b.w") | Set-Content -NoNewline -LiteralPath $shapes -Encoding UTF8
    if ((Run-Test) -ne 0) { Fail-Suite "run after editing a rule body failed" }
    if ((Count-Objs) -ne ($c1 + 1)) { Fail-Suite "editing one rule body compiled $((Count-Objs) - $c1) unit(s), want 1" }

    $util = Join-Path $T "su_util.hua"
    (Get-Content -Raw -LiteralPath $util) -replace "(?m)^>> \(4\) == 8\r?$", ">> (5) == 10" | Set-Content -NoNewline -LiteralPath $util -Encoding UTF8
    if ((Run-Test) -ne 0) { Fail-Suite "run after editing an example failed" }
    if ((Count-Objs) -ne ($c1 + 2)) { Fail-Suite "editing one example compiled $((Count-Objs) - $c1 - 1) unit(s), want 1" }

    (Get-Content -Raw -LiteralPath $util) -replace "(?m)^>> \(5\) == 10\r?$", ">> (5) == 11" | Set-Content -NoNewline -LiteralPath $util -Encoding UTF8
    if ((Run-Test) -eq 0) { Fail-Suite "a failing example in a helper module passed" }
    $out = Get-Content -Raw -LiteralPath $outFile
    if ($out -notmatch "su_util") { Fail-Suite "the failure does not name module su_util" }
    if ($out -notmatch "10 examples: 9 passed, 1 failed") { Fail-Suite "failing run summary" }

    $r = (& powershell -NoProfile -ExecutionPolicy Bypass -File $hua run (Join-Path $T "su_run.hua") 2>&1 | ForEach-Object { "$_" }) -join "`n"
    if ($LASTEXITCODE -ne 0 -or $r.Trim() -ne "hi 10 12") { Fail-Suite "hua run printed '$r', want 'hi 10 12'" }

    Remove-Item -Recurse -Force -LiteralPath (Join-Path $T "cache") -ErrorAction SilentlyContinue
    $env:HUA_SPLIT = "0"
    if ((Run-Test) -eq 0) { Fail-Suite "HUA_SPLIT=0 passed the failing example" }
    $out = Get-Content -Raw -LiteralPath $outFile
    if ($out -notmatch "10 examples: 9 passed, 1 failed") { Fail-Suite "HUA_SPLIT=0 summary" }
    $r = (& powershell -NoProfile -ExecutionPolicy Bypass -File $hua run (Join-Path $T "su_run.hua") 2>&1 | ForEach-Object { "$_" }) -join "`n"
    if ($LASTEXITCODE -ne 0 -or $r.Trim() -ne "hi 10 12") { Fail-Suite "HUA_SPLIT=0 hua run printed '$r'" }
    if ((Count-Objs) -ne 0) { Fail-Suite "HUA_SPLIT=0 cached $(Count-Objs) unit(s), want 0" }

    Write-Output "PASS split_units"
}
finally {
    if ($null -ne $origCache) { $env:HUA_UNIT_CACHE = $origCache } else { Remove-Item Env:HUA_UNIT_CACHE -ErrorAction SilentlyContinue }
    if ($null -ne $origSplit) { $env:HUA_SPLIT = $origSplit } else { Remove-Item Env:HUA_SPLIT -ErrorAction SilentlyContinue }
    Remove-Item -Recurse -Force -LiteralPath $T -ErrorAction SilentlyContinue
}
