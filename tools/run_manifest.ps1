# Windows twin of tools/run_manifest.sh (written on Linux, NOT run on Windows). Reads compiler\tests\MANIFEST.txt.
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\run_manifest.ps1 [-Manifest path]
# Manifest lines: "<class><TAB><path>[<TAB><text>]" (a line "<class> <path>" with spaces and no tab is still accepted); <text> must appear in the diagnostic on stderr (reject, rejectbuild).
# pass = `hua.cmd test` succeeds; reject = `hua.cmd check` fails with a diagnostic and no crash (exit code 1..125; a negative code such as 0xC0000005 is a crash); probe = `hua.cmd check` succeeds; support = a file only another fixture loads (listed, not run).
param([string]$Manifest = "")
$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location $Root
$BinHua = Join-Path $Root "bin\hua.exe"
$SeedC = Join-Path $Root "compiler\bootstrap\hua.c"
if (-not (Test-Path -LiteralPath $BinHua)) { Write-Error "run_manifest: missing $BinHua (run compiler\rebuild.cmd -Install)"; exit 1 }
if ((Get-Item -LiteralPath $SeedC).LastWriteTimeUtc -gt (Get-Item -LiteralPath $BinHua).LastWriteTimeUtc) {
    Write-Warning "run_manifest: bin\hua.exe is older than compiler\bootstrap\hua.c"
}
$sha = [System.Security.Cryptography.SHA256]::Create()
try { $fs = [System.IO.File]::OpenRead($BinHua); try { $binHash = ([System.BitConverter]::ToString($sha.ComputeHash($fs))).Replace("-", "").ToLowerInvariant() } finally { $fs.Dispose() } } finally { $sha.Dispose() }
Write-Host ("run_manifest: bin\hua.exe sha256 " + $binHash)
if (-not $Manifest) { $Manifest = Join-Path $Root "compiler\tests\MANIFEST.txt" }
$Hua = Join-Path $Root "hua.cmd"
$entries = @()
foreach ($line in Get-Content -LiteralPath $Manifest) {
    $t = $line.Trim()
    if ($t -eq "" -or $t.StartsWith("#")) { continue }
    $cls = ($t -split "\s+", 2)[0]
    $rest = $t.Substring($cls.Length).TrimStart()
    $p = $rest -split "`t", 2          # tab form: path, then optional text; legacy form has no tab
    $want = if ($p.Count -gt 1) { $p[1].Trim() } else { "" }
    $entries += [pscustomobject]@{ Class = $cls; Path = $p[0].Trim(); Want = $want }
}
$bad = 0
foreach ($e in $entries) {
    if (@("pass", "reject", "rejectbuild", "probe", "support", "astra") -notcontains $e.Class) { Write-Host "FAIL bad class '$($e.Class)' for $($e.Path)"; $bad = 1 }
    if (-not (Test-Path -LiteralPath $e.Path)) { Write-Host "FAIL listed but missing: $($e.Path)"; $bad = 1 }
}
$listed = $entries | ForEach-Object { ($_.Path -replace "\\", "/") }
$MDir = Split-Path -Parent (Resolve-Path -LiteralPath $Manifest).Path   # fixtures live beside their manifest
foreach ($f in Get-ChildItem -Recurse -Filter *.hua $MDir) {
    if (-not $f.FullName.StartsWith($Root + "\")) { continue }
    $rel = ($f.FullName.Substring($Root.Length + 1) -replace "\\", "/")
    if ($listed -notcontains $rel) { Write-Host "FAIL not classified in the manifest: $rel"; $bad = 1 }
}
if ($MDir -eq (Join-Path $Root "compiler\tests")) {   # the compiler's own files must be listed too (their `>>` examples run like any other fixture's)
    foreach ($f in Get-ChildItem -Filter *.hua (Join-Path $Root "compiler\src")) {
        if ($listed -notcontains "compiler/src/$($f.Name)") { Write-Host "FAIL not classified in the manifest: compiler/src/$($f.Name)"; $bad = 1 }
    }
}
foreach ($d in ($listed | Group-Object | Where-Object { $_.Count -gt 1 })) { Write-Host "FAIL listed twice: $($d.Name)"; $bad = 1 }
if ($bad) { Write-Host "run_manifest: the manifest is inconsistent"; exit 1 }

$fails = 0
$savedPluginRoot = $env:HUA_PLUGIN_ROOT   # restored at the end: a leaked value made later suites and the repo check fail
# Astra tests run under WSL (Ubuntu + python3). Where no WSL distro answers (GitHub's Windows runner), they are skipped with a visible line; the Linux CI job runs them.
$wslOk = $false
try { & wsl.exe --exec true 2>$null | Out-Null; $wslOk = ($LASTEXITCODE -eq 0) } catch { $wslOk = $false }
if ($wslOk -and -not (Test-Path -LiteralPath (Join-Path $Root "bin\hua"))) { $wslOk = $false }   # the Astra tests need the Linux compiler (bin/hua built under WSL in this folder, as hua.ps1 says)
foreach ($e in $entries) {
    if ($e.Class -eq "astra") {
        if (-not $wslOk) { Write-Host "skip astra (no WSL distro or no WSL-built bin/hua here; the Linux CI job runs it, and winverify.wsl runs it under WSL) $($e.Path)"; continue }
        $prevEap = $ErrorActionPreference; $ErrorActionPreference = "Continue"   # python writes its progress to stderr; with "Stop" PowerShell turns that into a terminating error
        & wsl.exe --exec python3 $e.Path 2>&1 | ForEach-Object { Write-Host "$_" }
        $wslRc = $LASTEXITCODE
        $ErrorActionPreference = $prevEap
        if ($wslRc -ne 0) { Write-Host "FAIL astra $($e.Path)"; $fails++ }
        else { Write-Host "ok   astra $($e.Path)" }
        continue
    }
    if ($e.Class -eq "support") { Write-Host "ok   support $($e.Path)"; continue }   # loaded by another fixture, not run by itself
    $f = $e.Path -replace "/", "\"
    $verb = if ($e.Class -eq "pass") { "test" } elseif ($e.Class -eq "rejectbuild") { "build" } else { "check" }
    $extra = if ($e.Class -eq "rejectbuild") { " -OutExe `"$env:TEMP\manifest_rb_$PID.exe`"" } else { "" }
    $fdir = (Split-Path -Parent $f) -replace "\\", "/"   # each fixture sees only its own shipped\ folder (the nearest one above a fixture that lives inside it)
    $cut = $fdir.IndexOf("/shipped/")
    if ($cut -ge 0) { $fdir = $fdir.Substring(0, $cut) }
    $env:HUA_PLUGIN_ROOT = Join-Path (Join-Path (Get-Location).Path $fdir) "shipped"
    if (($f -replace "\\", "/") -like "compiler/tests/native_plugin/*.hua" -or ($f -replace "\\", "/") -like "compiler/tests/sqlite_plugin/*.hua" -or ($f -replace "\\", "/") -like "compiler/tests/secrets_plugin/*.hua" -or ($f -replace "\\", "/") -like "compiler/tests/crypto_plugin/*.hua" -or ($f -replace "\\", "/") -like "compiler/tests/os_plugins/*.hua" -or ($f -replace "\\", "/") -like "compiler/tests/win_names/*.hua" -or ($f -replace "\\", "/") -like "compiler/tests/batch2/*.hua" -or ($f -replace "\\", "/") -like "compiler/tests/rv_faults/native_*.hua" -or ($f -replace "\\", "/") -like "compiler/tests/m3_pinning_win/*.hua" -or $fdir -like "plugins/*" -or $fdir -like "examples/*") { $env:HUA_PLUGIN_ROOT = Join-Path (Get-Location).Path "plugins" }   # Hooah's own plugins are tested against the real shipped set
    $errFile = Join-Path $env:TEMP "manifest_err_$PID.txt"
    $out = & cmd /c "`"$Hua`" $verb `"$f`"$extra 2>&1"
    $rc = $LASTEXITCODE
    $stderrHasWant = $true
    if ($e.Want -ne "" -and ($e.Class -eq "reject" -or $e.Class -eq "rejectbuild")) {   # the text must be on stderr, so the diagnostic is rerun with stderr alone
        & cmd /c "`"$Hua`" $verb `"$f`"$extra 2>`"$errFile`" >nul" | Out-Null
        $errText = [string](Get-Content -Raw -LiteralPath $errFile -ErrorAction SilentlyContinue)
        if ($null -eq $errText) { $errText = "" }
        $stderrHasWant = $errText.Contains($e.Want)
        Remove-Item -LiteralPath $errFile -ErrorAction SilentlyContinue
    }
    $ok = switch ($e.Class) {
        "pass"   { $rc -eq 0 -and ($e.Want -eq "" -or ([string]($out | Out-String)).Contains($e.Want)) }
        "probe"  { $rc -eq 0 -and ($e.Want -eq "" -or ([string]($out | Out-String)).Contains($e.Want)) }
        "rejectbuild" { $rc -gt 0 -and $rc -lt 126 -and (($out | Out-String).Trim() -ne "") -and $stderrHasWant }
        "reject" { $rc -gt 0 -and $rc -lt 126 -and (($out | Out-String).Trim() -ne "") -and $stderrHasWant }
    }
    if ($ok) { Write-Host "ok   $($e.Class) $($e.Path)" } else { Write-Host "FAIL $($e.Class) $($e.Path) (exit $rc)"; ($out | Out-String -Stream | Select-Object -First 8) | ForEach-Object { Write-Host "        | $_" }; $fails++ }
}
$env:HUA_PLUGIN_ROOT = $savedPluginRoot
Write-Host "run_manifest: $($entries.Count) fixtures, $fails failed"
exit ([int]($entries.Count -eq 0 -or $fails -gt 0))
