# Windows twin of run.sh: batch 2, "files and numbers" (Dec 2026).
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$D = "compiler\tests\batch2"; $T = Join-Path $Root "build\batch2_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force }
New-Item -ItemType Directory -Force $T | Out-Null
$script:fail = 0; $n = 0
function Write-Bad($m) { Write-Host "FAIL batch2: $m"; $script:fail = 1 }
# the output of a program, its lines joined; $script:peak is its peak memory in bytes
function Invoke-Peak($exe, $arg) {
    $p = Start-Process -FilePath $exe -ArgumentList "`"$arg`"" -NoNewWindow -PassThru -RedirectStandardOutput "$T\peak.txt"
    $null = $p.Handle; $script:peak = 0
    while (-not $p.HasExited) { $p.Refresh(); try { $script:peak = [Math]::Max($script:peak, $p.PeakWorkingSet64) } catch { }; Start-Sleep -Milliseconds 5 }
    (Get-Content -LiteralPath "$T\peak.txt") -join "|"
}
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

# 1.1: the story of write_handle.hua in a real folder gives what the fake gives; one leak warning; 5 GB with HUA_BIG=1
$n++; $o = Invoke-Hua "build `"$D\write_handle.hua`" -OutExe `"$T\wh.exe`""; if ($rc -ne 0) { Write-Bad "build write_handle.hua: $o" }
New-Item -ItemType Directory -Force "$T\wh" | Out-Null
$o = @(& "$T\wh.exe" "$T\wh"); if ($LASTEXITCODE -ne 0 -or @($o -match ": same$").Count -ne 7 -or $o -notcontains "64 MB in pieces: true") { Write-Bad "write_handle: $($o -join '|')" }
$n++; $o = Invoke-Hua "check `"$D\write_leak.hua`""
if (@([regex]::Matches($o, "is still open when")).Count -ne 1 -or -not $o.Contains('the file from `files.open_write`')) { Write-Bad "write_leak.hua: $o" }
# 1.8: the same for a Buffer; 64 MB in and out in 4 MB pieces takes the Buffer and little more
$n++; $o = Invoke-Hua "build `"$D\buffer_files.hua`" -OutExe `"$T\bf.exe`""; if ($rc -ne 0) { Write-Bad "build buffer_files.hua: $o" }
New-Item -ItemType Directory -Force "$T\bf" | Out-Null
$o = Invoke-Peak "$T\bf.exe" "$T\bf"
if ($o -ne "story: same|64 MB through a Buffer: true") { Write-Bad "buffer_files: $o" }
if ($peak -eq 0 -or $peak -ge 80MB) { Write-Bad "buffer_files: peak memory $peak bytes, want under 80 MB" }
# 1.4: the time of the last change, set and read back
$n++; $o = Invoke-Hua "build `"$D\times.hua`" -OutExe `"$T\tm.exe`""; if ($rc -ne 0) { Write-Bad "build times.hua: $o" }
New-Item -ItemType Directory -Force "$T\tm" | Out-Null
$o = @(& "$T\tm.exe" "$T\tm") -join "|"
if ($o -ne "story: same|1700000000000|far time: right") { Write-Bad "times: $o" }
# 1.5: the free space, within 5% of what the system says
$n++; $o = Invoke-Hua "build `"$D\space.hua`" -OutExe `"$T\sp.exe`""; if ($rc -ne 0) { Write-Bad "build space.hua: $o" }
$o = "$(& "$T\sp.exe" $T)"; $w = $o.Split(" "); $free = ([System.IO.DriveInfo]::new([System.IO.Path]::GetPathRoot($T))).AvailableFreeSpace
if (-not $o.EndsWith(" true true") -or [Math]::Abs([double]$w[0] - $free) -gt $free * 0.05) { Write-Bad "space: $o, the system says $free free" }
# 1.9: temporary files: the steps on a real disk; made for their owner only; a program that ends, exits or faults leaves none behind
$n++; $o = Invoke-Hua "build `"$D\temps.hua`" -OutExe `"$T\te.exe`""
if ($rc -ne 0) { Write-Bad "build temps.hua: $o" } else {
New-Item -ItemType Directory -Force "$T\te", "$T\te_tmp" | Out-Null
$left = { (@(Get-ChildItem -LiteralPath "$T\te", "$T\te_tmp" -Force -Name) | Sort-Object) -join " " }
$o = @(& "$T\te.exe" "$T\te" steps 2>&1) -join "|"
if ($o -ne "[true, true, true, true, true, true, true, true, true, true] true|4 true true NotFound a" -or (& $left) -ne "kept.png mine.txt") { Write-Bad "temps steps: $o left $(& $left)" }
$oldTmp = $env:TMP; $env:TMP = "$T\te_tmp"
$si = New-Object System.Diagnostics.ProcessStartInfo("$T\te.exe", "`"$T\te`" hold")
$si.UseShellExecute = $false; $si.RedirectStandardInput = $true; $si.RedirectStandardOutput = $true
$p = [System.Diagnostics.Process]::Start($si); $paths = @(1..4 | ForEach-Object { $p.StandardOutput.ReadLine() }); $me = [System.Security.Principal.WindowsIdentity]::GetCurrent().User
$n++; foreach ($q in $paths) {
    $acl = Get-Acl -LiteralPath $q; $rules = @($acl.GetAccessRules($true, $true, [System.Security.Principal.SecurityIdentifier]))
    if (-not $acl.AreAccessRulesProtected -or $rules.Count -ne 1 -or $rules[0].IdentityReference -ne $me) { Write-Bad "temps: $q may be used by others: $($acl.AccessToString)" }
}
if (-not "$($paths[1])".StartsWith("$T\te_tmp\hua-test-")) { Write-Bad "temps: not in TMP: $($paths -join '|')" }
else { Set-Content -LiteralPath "$($paths[1])\read_only.txt" -Value x; Set-ItemProperty -LiteralPath "$($paths[1])\read_only.txt" -Name IsReadOnly -Value $true }
$p.StandardInput.WriteLine(""); $p.StandardInput.Close(); $p.WaitForExit()
if ($p.ExitCode -ne 0 -or (& $left) -ne "kept.png mine.txt") { Write-Bad "temps hold: exit $($p.ExitCode), left $(& $left)" }
foreach ($how in @(@("end", 0), @("exit", 3), @("fault", 1))) {
    $n++; $o = @(& cmd /c "`"$T\te.exe`" `"$T\te`" $($how[0]) 2>&1 <nul" | ForEach-Object { "$_" }); $c = $LASTEXITCODE
    if ($c -ne $how[1] -or $o.Count -lt 4 -or (& $left) -ne "kept.png mine.txt") { Write-Bad "temps $($how[0]): exit $c, $($o -join '|'), left $(& $left)" }
}
$env:TMP = $oldTmp
}
# a program that makes no temporary file is linked without the code that removes them (6.6 KB in every program, and `rec` 8% slower)
$n++; [IO.File]::WriteAllText("$T\small.hua", "rule main(sys)`n    sys.print(`"hi`")`nend`n")
$o = Invoke-Hua "build `"$T\small.hua`" -OutExe `"$T\small.exe`""; if ($rc -ne 0) { Write-Bad "build small.hua: $o" }
$has = { param($exe) [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($exe)).Contains("SetFileInformationByHandle") }
if (& $has "$T\small.exe") { Write-Bad "a program with no temporary file carries the code that removes them" }
if (-not (& $has "$T\te.exe")) { Write-Bad "temps.exe has no SetFileInformationByHandle: the check above looks for the wrong name" }
if ($env:HUA_BIG -eq "1") {
    $n++; $o = Invoke-Hua "build `"$D\big_file.hua`" -OutExe `"$T\big.exe`""; if ($rc -ne 0) { Write-Bad "build big_file.hua: $o" }
    $o = Invoke-Peak "$T\big.exe" "$T\big.bin"
    Remove-Item -LiteralPath "$T\big.bin" -Force
    if ($o -ne "5368709120 HEADER67 far34 5368709120") { Write-Bad "big_file: $o" }
    Write-Host "batch2: 5 GB file, peak memory $([int]($peak / 1024)) KB"
    if ($peak -eq 0 -or $peak -ge 64MB) { Write-Bad "big_file: peak memory $peak bytes, want under 64 MB" }
}

if ($script:fail -eq 0) { Write-Host "batch2 (Windows): ok ($n checks)" }
exit $script:fail
