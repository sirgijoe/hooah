# Windows twin of run.sh: calls that gave a wrong answer with no error (B2, B94, B118; B78 is about /proc).
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$Hua = Join-Path $Root "hua.cmd"
$D = Join-Path $Root "compiler\tests\silent_wrong"
$T = Join-Path $Root "build\silent_wrong_win"
New-Item -ItemType Directory -Force $T | Out-Null
$fail = 0; $n = 0; $lines = @()
function Bad($m) { Write-Output "FAIL silent_wrong (Windows): $m"; $script:fail = 1 }
function Test-Line($want, $what) { $script:n++; if ($script:lines -cnotcontains $want) { Bad "${what}: lacks [$want]: $(($script:lines | Select-Object -First 12) -join ' | ')" } }

$lines = @(& cmd /c "`"$Hua`" build `"$D\child_streams.hua`" -OutExe `"$T\child_streams.exe`" 2>&1" | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0) { Bad "build child_streams.hua: $($lines -join ' | ')" }
"not a program" | Set-Content -LiteralPath "$T\made.exe" -Encoding ascii
$lines = @(& cmd /c "`"$T\child_streams.exe`" `"$T\child_streams.exe`" 2>&1" | ForEach-Object { "$_" })
$joined = $lines -join "`n"
$n++; if (-not $joined.Contains('binary: code 0, stdout [') -or -not $joined.Contains('stderr [frame 1 + frame 2], bytes 4')) { Bad "B2 binary output: lacks expected binary stdout/stderr/bytes: $(($lines | Select-Object -First 12) -join ' | ')" }
Test-Line 'fail: code 3, stdout [], stderr [no such codec], bytes 0' "B2 a failing child"
Test-Line 'much: 3000 lines out, 3000 lines err, mixed false' "B2 much on both"
Test-Line 'missing: Fail: proc: failed to start program: `no-such-program-here` is not found' "B94 no such program"
Test-Line 'fake: code 0, stdout [hi], stderr [], bytes 2' "B2 a fake"
$lines = @(& cmd /c "`"$T\child_streams.exe`" `"$T\made.exe`" 2>&1" | ForEach-Object { "$_" })
Test-Line "fail: Fail: proc: failed to start program: ``$T\made.exe`` is not a program this system can run" "B94 a file that is no program"
$lines = @(& cmd /c "`"$Hua`" run plugins\zones\tests\unknown_name.hua 2>&1" | ForEach-Object { "$_" })
if ($LASTEXITCODE -eq 0) { Bad "B118 a zone that is none did not fault" }
Test-Line 'fault[R804]: key is not in the map' "B118 a zone that is none"
Test-Line '0' "B118 UTC built by hand"
$lines = @(& cmd /c "`"$Hua`" build `"$D\list_denied.hua`" -OutExe `"$T\list_denied.exe`" 2>&1" | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0) { Bad "build list_denied.hua: $($lines -join ' | ')" }
New-Item -ItemType Directory -Force "$T\locked" | Out-Null
$me = [System.Security.Principal.WindowsIdentity]::GetCurrent().Name
& icacls "$T\locked" /deny "${me}:(RD)" | Out-Null
$lines = @(& "$T\list_denied.exe" "$T\locked" | ForEach-Object { "$_" })
& icacls "$T\locked" /remove:d "$me" | Out-Null
Test-Line 'denied' "B15 a folder that may not be listed"
$lines = @(& "$T\list_denied.exe" "$T\no-such-folder" | ForEach-Object { "$_" })
Test-Line 'not found' "B15 a folder that is not there"
# bin\hua.exe only writes C: `-o x.exe -Gui` wrote the C to a file called "-o" and said "compiled"
Push-Location $T
Remove-Item -LiteralPath "$T\-o" -ErrorAction SilentlyContinue
$lines = @(& cmd /c "`"$Root\bin\hua.exe`" build `"$D\list_denied.hua`" -o out.exe -Gui 2>&1" | ForEach-Object { "$_" })
$code = $LASTEXITCODE; $n++
if ($code -ne 2 -or (Test-Path -LiteralPath "$T\-o") -or -not (($lines -join " ") -like "*hua.cmd*")) { Bad "raw build with -o: code ${code}: $($lines -join ' | ')" }
$lines = @(& cmd /c "`"$Root\bin\hua.exe`" build `"$D\list_denied.hua`" out.c -Gui 2>&1" | ForEach-Object { "$_" })
$code = $LASTEXITCODE; $n++
if ($code -ne 2) { Bad "raw build with -Gui: code ${code}: $($lines -join ' | ')" }
Pop-Location
if ($fail -eq 0) { Write-Output "PASS silent_wrong (Windows, $n checks)" }
exit $fail
