# A junction inside a scoped folder that points outside it must be refused. Junctions need no admin rights.
$ErrorActionPreference = "Continue"
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Set-Location -LiteralPath $root
$t = Join-Path $root "build\junction_win"
if (Test-Path -LiteralPath "$t\scope\link") { & cmd /c rmdir "$t\scope\link" }   # rmdir removes the link only, never what it points at
Remove-Item -Recurse -Force $t -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$t\scope", "$t\outside" | Out-Null
Set-Content -LiteralPath "$t\scope\in.txt" -Value "inside" -NoNewline
Set-Content -LiteralPath "$t\outside\s.txt" -Value "secret" -NoNewline
& cmd /c mklink /J "$t\scope\link" "$t\outside" | Out-Null
if (-not (Test-Path -LiteralPath "$t\scope\link\s.txt")) { Write-Output "FAIL junction_win: could not make the junction"; exit 1 }
$out = @(& .\hua.cmd run compiler\tests\junction_win\probe.hua -- "$t\scope" 2>&1 | ForEach-Object { "$_" })
& cmd /c rmdir "$t\scope\link"
if (-not ($out -contains "in: inside") -or -not ($out -contains 'escape: fs.Denied(path: "link/s.txt")')) {
    Write-Output "FAIL junction_win"
    $out | ForEach-Object { Write-Output $_ }
    exit 1
}
Write-Output "PASS junction_win"
