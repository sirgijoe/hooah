# Windows twin of run.sh: the checked run mode (HUA_VERIFY=1). The test that writes a wrong type into the C is in run.sh only.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$D = "compiler\tests\verify"; $T = Join-Path $Root "build\verify_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force }
New-Item -ItemType Directory -Force $T | Out-Null
$script:fail = 0; $n = 0
function Write-Bad($m) { Write-Host "FAIL verify: $m"; $script:fail = 1 }
function Invoke-Hua($line) { $o = @(& cmd /c "`"$Root\hua.cmd`" $line 2>&1" | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE; $o -join "|" }
$saved = @{}
foreach ($k in "HUA_VERIFY", "HUA_VERIFY_REPORT", "HUA_VERIFY_ITEMS") { $saved[$k] = [Environment]::GetEnvironmentVariable($k); [Environment]::SetEnvironmentVariable($k, $null) }

$n++; & "$Root\bin\hua.exe" test "$D\ok.hua" "$T\off.c" *> $null
if ($LASTEXITCODE -ne 0) { Write-Bad "ok.hua does not build" }
elseif (Select-String -LiteralPath "$T\off.c" -Pattern "hua_v\(|hua_verify" -Quiet) { Write-Bad "the mode is off, but the C has its tests" }

$n++; $env:HUA_VERIFY = "1"; $env:HUA_VERIFY_REPORT = "$T\rep"
$o = Invoke-Hua "test $D\ok.hua"
if ($rc -ne 0 -or $o -notmatch "13 examples: 13 passed") { Write-Bad "ok.hua under the mode (exit $rc): $o" }
if (Test-Path -LiteralPath "$T\rep") { $r = @(Select-String -LiteralPath "$T\rep" -Pattern "^(HOLE|UNKNOWN)"); if ($r.Count) { Write-Bad "ok.hua is correct, but reported: $($r[0].Line)" } }
$env:HUA_VERIFY_REPORT = $null

# a Result known by half (`Text!_`) and an Option around a Result (`(Int!Text)?`) are types the mode reads too
$n++; $env:HUA_VERIFY_REPORT = "$T\rep3"
$o = Invoke-Hua "test compiler\tests\result_slots\half_good.hua"
if ($rc -ne 0) { Write-Bad "half_good.hua under the mode (exit $rc): $o" }
if (Test-Path -LiteralPath "$T\rep3") { $r = @(Select-String -LiteralPath "$T\rep3" -Pattern "^HOLE"); if ($r.Count) { Write-Bad "half_good.hua is correct, but reported: $($r[0].Line)" } }
$env:HUA_VERIFY_REPORT = $null

# generic records: each field is tested against the type argument the record was made with. With the compiler in use and with Visual Studio's,
# which does not merge equal string literals in a test build as the others do
$cc0 = "$env:HUA_CC"   # "" when unset: a null would be dropped below
foreach ($cc in @($cc0, "msvc" | Select-Object -Unique)) {
    $env:HUA_CC = $cc; $with = if ($cc) { "HUA_CC=$cc" } else { "the default C compiler" }
    foreach ($g in "ops", "uses", "json_csv", "places") {
        $say = if ($g -eq "uses") { "^HOLE" } else { "^(HOLE|UNKNOWN)" }   # a generic rule of another module does not say where a type of this one is declared
        $rep = "$T\rep_$g$cc"; $n++; $env:HUA_VERIFY = "1"; $env:HUA_VERIFY_REPORT = $rep
        $o = Invoke-Hua "test compiler\tests\generic_data\$g.hua"
        if ($rc -ne 0) { Write-Bad "generic_data\$g.hua under the mode, $with (exit $rc): $o" }
        if (Test-Path -LiteralPath $rep) { $r = @(Select-String -LiteralPath $rep -Pattern $say); if ($r.Count) { Write-Bad "generic_data\$g.hua is correct, but reported ($with): $($r[0].Line)" } }
        else { Write-Bad "generic_data\$g.hua ($with): the mode wrote no report" }
    }
}
$env:HUA_CC = $cc0
$env:HUA_VERIFY_REPORT = $null

foreach ($f in Get-ChildItem "$D\holes\*.hua" -Exclude *_lib.hua -ErrorAction SilentlyContinue) {
    $n++; $env:HUA_VERIFY = $null; $o = Invoke-Hua "check $D\holes\$($f.Name)"
    if ($rc -ne 0) { continue }
    $env:HUA_VERIFY = "1"; $o = Invoke-Hua "run $D\holes\$($f.Name)"
    if ($rc -eq 0 -or $o -notmatch "fault\[R816\]") { Write-Bad "$($f.Name): passes check and the mode does not stop it (exit $rc): $o" }
}
foreach ($k in $saved.Keys) { [Environment]::SetEnvironmentVariable($k, $saved[$k]) }
if ($script:fail -eq 0) { Write-Host "verify (Windows): ok ($n checks)" }
exit $script:fail
