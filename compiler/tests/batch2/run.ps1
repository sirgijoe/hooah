# Windows twin of run.sh: batch 2, "files and numbers" (Dec 2026).
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$D = "compiler\tests\batch2"; $T = Join-Path $Root "build\batch2_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force }
New-Item -ItemType Directory -Force $T | Out-Null
$script:fail = 0; $n = 0
function Write-Bad($m) { Write-Host "FAIL batch2: $m"; $script:fail = 1 }
function Invoke-Hua($line) { $o = @(& cmd /c "`"$Root\hua.cmd`" $line 2>&1" | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE; $o -join "|" }

# 1.7: two modules with a variant of the same name: the checked run mode tells their types apart, and a rename of one leaves the other
$n++; $env:HUA_VERIFY = "1"; $env:HUA_VERIFY_REPORT = "$T\rep"
$o = Invoke-Hua "test $D\same_name.hua"
$env:HUA_VERIFY = $null; $env:HUA_VERIFY_REPORT = $null
if ($rc -ne 0) { Write-Bad "same_name.hua under HUA_VERIFY: $o" }
if ((Test-Path -LiteralPath "$T\rep") -and (Select-String -LiteralPath "$T\rep" -Pattern "^HOLE" -Quiet)) { Write-Bad "same_name.hua reported: $(Get-Content -LiteralPath "$T\rep" -TotalCount 1)" }
$n++; Copy-Item -Recurse "$D\rename" "$T\ren"
$o = Invoke-Hua "impact `"$T\ren\a_mod.hua`" OutOfRange"
if ($o -notmatch "6 sites, 2 files" -or $o -match "b_mod") { Write-Bad "impact of a_mod's OutOfRange: $o" }
$o = Invoke-Hua "rename `"$T\ren\a_mod.hua`" OutOfRange Beyond"
if ($rc -ne 0) { Write-Bad "rename: $o" }
$m = Get-Content -Raw -LiteralPath "$T\ren\main.hua"; $b = Get-Content -Raw -LiteralPath "$T\ren\b_mod.hua"
if ($b -cne (Get-Content -Raw -LiteralPath "$D\rename\b_mod.hua")) { Write-Bad "the rename changed b_mod.hua" }
if (-not $m.Contains("a_mod.Beyond(n)") -or -not $m.Contains("b_mod.OutOfRange(n)")) { Write-Bad "the rename in main.hua: $m" }
$o = Invoke-Hua "test `"$T\ren\main.hua`""
if ($rc -ne 0) { Write-Bad "the renamed project fails: $o" }

# every fault, in the typed and in the untyped build
foreach ($ty in "1", "0") {
    $env:HUA_TYPED = $ty; $o = Invoke-Hua "build `"$D\faults.hua`" -OutExe `"$T\faults$ty.exe`""; $env:HUA_TYPED = $null
    $n++; if ($rc -ne 0) { Write-Bad "build faults.hua (typed $ty): $o"; continue }
    Push-Location $T
    foreach ($line in [System.IO.File]::ReadAllLines("$Root\$D\faults.expected")) {
        $c, $want = $line.Split("`t")
        $n++; $o = @(& cmd /c "`"$T\faults$ty.exe`" $c 2>&1 <nul" | ForEach-Object { "$_" }) -join "|"
        if ($LASTEXITCODE -eq 0 -or -not $o.Contains($want)) { Write-Bad "fault $c (typed $ty): $o" }
    }
    Pop-Location
}

if ($script:fail -eq 0) { Write-Host "batch2 (Windows): ok ($n checks)" }
exit $script:fail
