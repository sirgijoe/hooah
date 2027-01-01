# Checks the parts of tools\prepush.ps1 and tools\run_winsuites.ps1 that decide what counts as tested: the steps read from
# ci-windows.yml, and a suite that leaves something out. Takes a few seconds and builds nothing.
# Run: powershell -NoProfile -ExecutionPolicy Bypass -File tools\test_prepush.ps1     Prints `PASS prepush` or FAIL lines; exit 1 then.
$ErrorActionPreference = "Continue"
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$T = Join-Path ([System.IO.Path]::GetTempPath()) ("test_prepush." + [guid]::NewGuid().ToString("N").Substring(0, 8))
New-Item -ItemType Directory -Force -Path "$T\r\tools", "$T\r\compiler\tests\sha", "$T\r\compiler\tests\rtcache" | Out-Null
$script:bad = 0
function Bad($what) { Write-Output "FAIL prepush: $what"; $script:bad = 1 }
$yml = [System.IO.File]::ReadAllText("$root\.github\workflows\ci-windows.yml") -replace "`r`n", "`n"
function Steps($text) {
    [System.IO.File]::WriteAllText("$T\w.yml", $text); $env:HUA_PREPUSH_WORKFLOW = "$T\w.yml"
    $script:out = @(& powershell -NoProfile -ExecutionPolicy Bypass -File "$root\tools\prepush.ps1" -ListWindows); $script:rc = $LASTEXITCODE
    Remove-Item env:HUA_PREPUSH_WORKFLOW
}
# what, text in the file, its replacement, a line the list must have, exit code
function Drift($what, $from, $to, $line, $code) {
    $new = $yml.Replace($from, $to)
    if ($new -ceq $yml) { Bad "${what}: the edit changed nothing"; return }
    Steps $new
    if ($script:rc -ne $code -or -not @($script:out | Where-Object { $_.Contains($line) }).Count) { Bad "${what}: exit $($script:rc), want $code with ``$line``: $($script:out -join ' | ')" }
}
try {
    Steps $yml
    if ($rc -ne 0) { Bad "the real ci-windows.yml: $(@($out | Where-Object { $_ -like 'NOT*' }) -join ' | ')" }
    $runs = [regex]::Matches($yml, '(?m)^\s+(- )?run:').Count
    $found = @($out | Where-Object { $_ -match '^[a-z]+: (cmd|pwsh): .' }).Count
    if ($runs -lt 5 -or $runs -ne $found) { Bad "ci-windows.yml has $runs run steps, $found were read" }
    if ($out -notcontains "suites: pwsh: ./tools/run_winsuites.ps1 -j 4") { Bad "the suites step is not read word for word" }
    if ($out -notcontains "manifest: pwsh: HUA_TEST_TIMEOUT=120 ./tools/run_manifest.ps1 -j 4") { Bad "the variable of the manifest step is not read" }
    Drift "a changed flag" "run_winsuites.ps1 -j 4" "run_winsuites.ps1 -j 2" "suites: pwsh: ./tools/run_winsuites.ps1 -j 2" 0
    Drift "an unknown key" "        shell: cmd`n" "        shell: cmd`n        working-directory: compiler`n" "NOT UNDERSTOOD in ci-windows.yml: working-directory: compiler" 1
    Drift "an unknown action" "ilammy/msvc-dev-cmd@v1" "someone/setup@v1" "NOT UNDERSTOOD in ci-windows.yml: uses: someone/setup@v1" 1
    Drift "another system" "runs-on: windows-latest" "runs-on: windows-11-arm" "NOT UNDERSTOOD in ci-windows.yml: runs-on: windows-11-arm" 1
    Drift "another shell" "        shell: cmd`n" "        shell: bash`n" "NOT UNDERSTOOD in ci-windows.yml: shell: bash" 1

    # a suite that leaves something out, in a stand-in repository
    Copy-Item -LiteralPath "$root\tools\run_winsuites.ps1" -Destination "$T\r\tools"
    "allow windows sha this is allowed`nneed windows cmd" | Set-Content -LiteralPath "$T\r\tools\skips.txt"
    function Suite($name, $line, $strict) {
        "Write-Output '$line'" | Set-Content -LiteralPath "$T\r\compiler\tests\$name\run.ps1"
        $env:HUA_STRICT_SKIPS = $strict
        $script:out = @(& powershell -NoProfile -ExecutionPolicy Bypass -File "$T\r\tools\run_winsuites.ps1" -Only $name); $script:rc = $LASTEXITCODE
    }
    $was = $env:HUA_STRICT_SKIPS
    Suite "sha" "note sha: no right to make a link here; that part was not run" ""; if ($rc -ne 0) { Bad "a note fails without HUA_STRICT_SKIPS: $out" }
    Suite "sha" "note sha: no right to make a link here; that part was not run" "1"; if ($rc -ne 1 -or "$out" -notmatch "FAIL sha \(left out here") { Bad "a note about a part left out passes: $out" }
    Suite "sha" "note sha: this is allowed, skipped" "1"; if ($rc -ne 0) { Bad "an allowed note fails: $out" }
    Suite "sha" "note sha: the picture takes 5 KiB" "1"; if ($rc -ne 0) { Bad "a note that skips nothing fails: $out" }
    "gap windows sha a known gap" | Set-Content -LiteralPath "$T\r\tools\skips.txt"
    Suite "sha" "note sha: a known gap, not run" "1"; if ($rc -ne 0 -or "$out" -notmatch "SKIP sha: tested on GitHub only") { Bad "a known gap is not named: $out" }
    Suite "rtcache" "SKIP rtcache: no gcc" "1"; if ($rc -ne 1) { Bad "a SKIP of rtcache passes: $out" }
    "need windows no-such-program" | Set-Content -LiteralPath "$T\r\tools\skips.txt"
    Suite "sha" "PASS sha" "1"; if ($rc -ne 1 -or "$out" -notmatch "no-such-program") { Bad "a missing program passes: $out" }
    Suite "sha" "PASS sha" ""; if ($rc -ne 0) { Bad "a missing program fails without HUA_STRICT_SKIPS: $out" }
    $env:HUA_STRICT_SKIPS = $was
}
finally { Remove-Item -LiteralPath $T -Recurse -Force -ErrorAction SilentlyContinue }
if ($script:bad) { exit 1 }
Write-Output "PASS prepush"
exit 0
