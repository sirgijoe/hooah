# Windows twin of tools/run_manifest.sh (written on Linux, NOT run on Windows). Reads compiler\tests\MANIFEST.txt.
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\run_manifest.ps1 [-Manifest path]
# pass = `hua.cmd test` succeeds; reject = `hua.cmd check` fails with a diagnostic and no crash (exit code 1..125; a negative code such as 0xC0000005 is a crash); probe = `hua.cmd check` succeeds.
param([string]$Manifest = "")
$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location $Root
if (-not $Manifest) { $Manifest = Join-Path $Root "compiler\tests\MANIFEST.txt" }
$Hua = Join-Path $Root "hua.cmd"
$entries = @()
foreach ($line in Get-Content -LiteralPath $Manifest) {
    $t = $line.Trim()
    if ($t -eq "" -or $t.StartsWith("#")) { continue }
    $p = $t -split "\s+", 2
    $entries += [pscustomobject]@{ Class = $p[0]; Path = $p[1] }
}
$bad = 0
foreach ($e in $entries) {
    if (@("pass", "reject", "rejectbuild", "probe") -notcontains $e.Class) { Write-Host "FAIL bad class '$($e.Class)' for $($e.Path)"; $bad = 1 }
    if (-not (Test-Path -LiteralPath $e.Path)) { Write-Host "FAIL listed but missing: $($e.Path)"; $bad = 1 }
}
$listed = $entries | ForEach-Object { ($_.Path -replace "\\", "/") }
foreach ($f in Get-ChildItem -Recurse -Filter *.hua "compiler\tests") {
    $rel = ($f.FullName.Substring($Root.Length + 1) -replace "\\", "/")
    if ($listed -notcontains $rel) { Write-Host "FAIL not classified in the manifest: $rel"; $bad = 1 }
}
foreach ($d in ($listed | Group-Object | Where-Object { $_.Count -gt 1 })) { Write-Host "FAIL listed twice: $($d.Name)"; $bad = 1 }
if ($bad) { Write-Host "run_manifest: the manifest is inconsistent"; exit 1 }

$fails = 0
foreach ($e in $entries) {
    $f = $e.Path -replace "/", "\"
    $verb = if ($e.Class -eq "pass") { "test" } elseif ($e.Class -eq "rejectbuild") { "build" } else { "check" }
    $extra = if ($e.Class -eq "rejectbuild") { " -OutExe `"$env:TEMP\manifest_rb.exe`"" } else { "" }
    $out = & cmd /c "`"$Hua`" $verb `"$f`"$extra 2>&1"
    $rc = $LASTEXITCODE
    $ok = switch ($e.Class) {
        "pass"   { $rc -eq 0 }
        "probe"  { $rc -eq 0 }
        "rejectbuild" { $rc -gt 0 -and $rc -lt 126 -and (($out | Out-String).Trim() -ne "") }
        "reject" { $rc -gt 0 -and $rc -lt 126 -and (($out | Out-String).Trim() -ne "") }
    }
    if ($ok) { Write-Host "ok   $($e.Class) $($e.Path)" } else { Write-Host "FAIL $($e.Class) $($e.Path) (exit $rc)"; $fails++ }
}
Write-Host "run_manifest: $($entries.Count) fixtures, $fails failed"
exit ([int]($fails -gt 0))
