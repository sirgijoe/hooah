# Windows: the runtime fixes from the Dec 2026 cold reviews.
$ErrorActionPreference = "Continue"
$root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$w = Join-Path ([IO.Path]::GetTempPath()) ("review" + [Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force $w | Out-Null
Copy-Item (Join-Path $PSScriptRoot "real.hua") $w
Push-Location $w
$out = @(& cmd /c "`"$root\hua.cmd`" run real.hua" 2>&1 | ForEach-Object { "$_" })
$fail = 0
foreach ($want in @('shrink 72000000', 'remove Absent Hold(1) 2 1', 'child child-only 7', 'parent Absent')) {
    if ($out -cnotcontains $want) { Write-Output "FAIL review_fixes: missing $want"; $fail = 1 }
}
$out2 = @(& cmd /c "`"$root\hua.cmd`" run real.hua -- blowup" 2>&1 | ForEach-Object { "$_" })
if (-not ($out2 -match 'R809')) { Write-Output "FAIL review_fixes: a runaway replace did not fault R809"; $fail = 1 }
Pop-Location
Remove-Item -Recurse -Force $w
if ($fail) { $out + $out2; exit 1 }
Write-Output "PASS review_fixes"
