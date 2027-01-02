# Windows twin of tools/run_manifest.sh (written on Linux, NOT run on Windows). Reads compiler\tests\MANIFEST.txt.
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\run_manifest.ps1 [-j N] [-Manifest path]      (-j: that many fixtures at once; default 1)
# With -j the results are the same lines in the same (manifest) order: N worker copies of this script take fixtures one by one, each in its own
# process with its own temp folder, and this one prints each result when everything listed before it is done. astra tests run after the workers.
# Manifest lines: "<class><TAB><path>[<TAB><text>]" (a line "<class> <path>" with spaces and no tab is still accepted); <text> must appear in the diagnostic on stderr (reject, rejectbuild).
# pass = `hua.cmd test` succeeds; reject = `hua.cmd check` fails with a diagnostic and no crash (exit code 1..125; a negative code such as 0xC0000005 is a crash); probe = `hua.cmd check` succeeds; support = a file only another fixture loads (listed, not run).
param([string]$Manifest = "", [Alias("j")][ValidateRange(1, 64)][int]$Jobs = 1, [string]$WorkerDir = "", [int]$WorkerId = 0)   # -WorkerDir, -WorkerId: used by -j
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
if (-not $WorkerDir) { Write-Host ("run_manifest: bin\hua.exe sha256 " + $binHash) }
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
# One fixture that is run by itself (not astra, not support): its result lines and whether it failed. The serial run and the -j workers both use this.
function Invoke-Fixture($e) {
    $f = $e.Path -replace "/", "\"
    $verb = if ($e.Class -eq "pass") { "test" } elseif ($e.Class -eq "rejectbuild") { "build" } else { "check" }
    $extra = if ($e.Class -eq "rejectbuild") { " -OutExe `"$env:TEMP\manifest_rb_$PID.exe`"" } else { "" }
    $fdir = (Split-Path -Parent $f) -replace "\\", "/"   # each fixture sees only its own shipped\ folder (the nearest one above a fixture that lives inside it)
    $cut = $fdir.IndexOf("/shipped/")
    if ($cut -ge 0) { $fdir = $fdir.Substring(0, $cut) }
    $env:HUA_PLUGIN_ROOT = Join-Path (Join-Path (Get-Location).Path $fdir) "shipped"
    if (($f -replace "\\", "/") -like "compiler/tests/native_plugin/*.hua" -or ($f -replace "\\", "/") -like "compiler/tests/sqlite_plugin/*.hua" -or ($f -replace "\\", "/") -like "compiler/tests/secrets_plugin/*.hua" -or ($f -replace "\\", "/") -like "compiler/tests/crypto_plugin/*.hua" -or ($f -replace "\\", "/") -like "compiler/tests/os_plugins/*.hua" -or ($f -replace "\\", "/") -like "compiler/tests/win_names/*.hua" -or ($f -replace "\\", "/") -like "compiler/tests/batch2/*.hua" -or ($f -replace "\\", "/") -like "compiler/tests/rv_faults/native_*.hua" -or ($f -replace "\\", "/") -like "compiler/tests/m3_pinning_win/*.hua" -or ($f -replace "\\", "/") -like "compiler/tests/supervise/*.hua" -or $fdir -like "plugins/*" -or $fdir -like "examples/*") { $env:HUA_PLUGIN_ROOT = Join-Path (Get-Location).Path "plugins" }   # Hooah's own plugins are tested against the real shipped set
    $errFile = Join-Path $env:TEMP "manifest_err_$PID.txt"
    $stderrHasWant = $true
    if ($e.Want -ne "" -and ($e.Class -eq "reject" -or $e.Class -eq "rejectbuild")) {   # the text must be on stderr: one run, with stderr kept apart
        $out = @(& cmd /c "`"$Hua`" $verb `"$f`"$extra 2>`"$errFile`"")
        $rc = $LASTEXITCODE
        $errText = [string](Get-Content -Raw -LiteralPath $errFile -ErrorAction SilentlyContinue)
        if ($null -eq $errText) { $errText = "" }
        $stderrHasWant = $errText.Contains($e.Want)
        $out += @($errText -split "\r?\n" | Where-Object { $_ -ne "" })   # for the "no diagnostic" test and the lines shown on a failure
        Remove-Item -LiteralPath $errFile -ErrorAction SilentlyContinue
    }
    else {
        $out = & cmd /c "`"$Hua`" $verb `"$f`"$extra 2>&1"
        $rc = $LASTEXITCODE
    }
    $ok = switch ($e.Class) {
        "pass"   { $rc -eq 0 -and ($e.Want -eq "" -or ([string]($out | Out-String)).Contains($e.Want)) }
        "probe"  { $rc -eq 0 -and ($e.Want -eq "" -or ([string]($out | Out-String)).Contains($e.Want)) }
        "rejectbuild" { $rc -gt 0 -and $rc -lt 126 -and (($out | Out-String).Trim() -ne "") -and $stderrHasWant }
        "reject" { $rc -gt 0 -and $rc -lt 126 -and (($out | Out-String).Trim() -ne "") -and $stderrHasWant }
    }
    if ($ok) { $lines = @("ok   $($e.Class) $($e.Path)") } else { $lines = @("FAIL $($e.Class) $($e.Path) (exit $rc)") + @(($out | Out-String -Stream | Select-Object -First 8) | ForEach-Object { "        | $_" }) }
    return [pscustomobject]@{ Failed = (-not $ok); Lines = $lines }
}
if ($WorkerDir) {   # worker of -j: take every fixture no other worker has taken; the result goes to <index>.out (first line 1 = failed)
    $tmp = Join-Path $WorkerDir "tmp$WorkerId"   # own temp folder: the files below and every hua.cmd work folder go there
    New-Item -ItemType Directory -Force -Path $tmp | Out-Null
    $env:TEMP = $tmp; $env:TMP = $tmp
    $utf8 = New-Object System.Text.UTF8Encoding($false)
    for ($i = 0; $i -lt $entries.Count; $i++) {
        $e = $entries[$i]
        if ($e.Class -eq "astra" -or $e.Class -eq "support") { continue }
        try { [System.IO.File]::Open((Join-Path $WorkerDir "$i.claim"), [System.IO.FileMode]::CreateNew).Dispose() } catch [System.IO.IOException] { continue }
        try { $r = Invoke-Fixture $e }
        catch { $r = [pscustomobject]@{ Failed = $true; Lines = @("FAIL $($e.Class) $($e.Path) (the runner stopped: $($_.Exception.Message))") } }
        $part = Join-Path $WorkerDir "$i.part"
        [System.IO.File]::WriteAllLines($part, [string[]](@([string][int]$r.Failed) + @($r.Lines)), $utf8)
        [System.IO.File]::Move($part, (Join-Path $WorkerDir "$i.out"))   # renamed when complete, so a half-written result is never read
    }
    exit 0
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
$workers = @()
$parDir = ""
try {
if ($Jobs -gt 1) {
    $parDir = Join-Path $env:TEMP ("manifest_j_" + [guid]::NewGuid().ToString("N").Substring(0, 8))
    New-Item -ItemType Directory -Force -Path $parDir | Out-Null
    for ($k = 1; $k -le $Jobs; $k++) {
        $argLine = "-NoProfile -ExecutionPolicy Bypass -File `"$($MyInvocation.MyCommand.Path)`" -Manifest `"$Manifest`" -WorkerDir `"$parDir`" -WorkerId $k"
        $workers += Start-Process -FilePath powershell.exe -ArgumentList $argLine -NoNewWindow -PassThru -RedirectStandardOutput (Join-Path $parDir "worker$k.log") -RedirectStandardError (Join-Path $parDir "worker$k.err")
    }
}
for ($i = 0; $i -lt $entries.Count; $i++) {
    $e = $entries[$i]
    if ($e.Class -eq "astra") {
        foreach ($w in $workers) { $w.WaitForExit() }   # astra tests run alone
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
    if ($Jobs -eq 1) { $r = Invoke-Fixture $e }
    else {
        $res = Join-Path $parDir "$i.out"
        while (-not (Test-Path -LiteralPath $res)) {
            if (@($workers | Where-Object { -not $_.HasExited }).Count -eq 0) { break }
            Start-Sleep -Milliseconds 100
        }
        if (Test-Path -LiteralPath $res) {
            $t = [System.IO.File]::ReadAllLines($res)
            $r = [pscustomobject]@{ Failed = ($t[0] -ne "0"); Lines = @($t | Select-Object -Skip 1) }
        } else { $r = [pscustomobject]@{ Failed = $true; Lines = @("FAIL $($e.Class) $($e.Path) (no result: a worker died)") } }
    }
    $r.Lines | ForEach-Object { Write-Host $_ }
    if ($r.Failed) { $fails++; if ($env:GITHUB_ACTIONS -and $fails -le 10) { Write-Host "::error title=manifest::$(@($r.Lines)[0])" } }
}
}
finally {
    if ($parDir) {
        $workers | Where-Object { -not $_.HasExited } | ForEach-Object { & taskkill.exe /T /F /PID $_.Id 2>$null | Out-Null }   # only after an interrupt or error
        Get-ChildItem -LiteralPath $parDir -Filter "worker*.err" | Where-Object { $_.Length -gt 0 } | ForEach-Object { Get-Content -LiteralPath $_.FullName | ForEach-Object { Write-Host "worker stderr: $_" } }
        Remove-Item -LiteralPath $parDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}
$env:HUA_PLUGIN_ROOT = $savedPluginRoot
Write-Host "run_manifest: $($entries.Count) fixtures, $fails failed"
exit ([int]($entries.Count -eq 0 -or $fails -gt 0))
