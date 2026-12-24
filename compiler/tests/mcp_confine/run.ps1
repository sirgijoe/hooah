# `hua mcp --root`: every tool keeps what it reads, prints and writes inside the root, project-wide ones too (S6, Dec 2026). See driver.hua.
# Folder links are junctions (no admin rights). Links to files need a privilege (developer mode); without it that part is left out, with a note.
$ErrorActionPreference = "Continue"
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Set-Location -LiteralPath $root
$drv = "compiler\tests\mcp_confine\driver.hua"
$hua = if ($env:HUA_BIN) { $env:HUA_BIN } else { Join-Path $root "bin\hua.exe" }
$w = Join-Path ([System.IO.Path]::GetTempPath()) ("mcp_confine." + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force $w | Out-Null
$rc = 1
try {
    & .\hua.cmd run $drv -- make $w
    if ($LASTEXITCODE -ne 0) { Write-Output "FAIL mcp_confine: make"; exit 1 }
    & cmd /c mklink /J "$w\b\root\out" "$w\b\outside" | Out-Null
    if (-not (Test-Path -LiteralPath "$w\b\root\out\vault.hua")) { Write-Output "FAIL mcp_confine: could not make the junction"; exit 1 }
    $files = "yes"
    foreach ($l in @(@("b\root\vault.hua", "b\outside\vault.hua"), @("b\root\many\link.hua", "b\outside\vault.hua"), @("b\root\dang\made.hua", "b\outside\made.hua"), @("b\outside\back.hua", "b\root\many\one.hua"))) {
        & cmd /c "mklink `"$w\$($l[0])`" `"$w\$($l[1])`" >nul 2>nul"
        if ($LASTEXITCODE -ne 0) { $files = "no" }
    }
    if ($files -eq "no") { Write-Output "note mcp_confine: this user cannot make links to files; those calls were left out" }
    & .\hua.cmd run $drv -- check $hua $w $files
    $rc = $LASTEXITCODE
} finally {
    if (Test-Path -LiteralPath "$w\b\root\out") { & cmd /c rmdir "$w\b\root\out" }   # removes the junction only
    Remove-Item -Recurse -Force -LiteralPath $w -ErrorAction SilentlyContinue
}
if ($rc -ne 0) { Write-Output "FAIL mcp_confine"; exit 1 }
Write-Output "PASS mcp_confine"
