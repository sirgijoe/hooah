param(
    [switch]$Install
)

$ErrorActionPreference = "Stop"
$CompDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = Split-Path -Parent $CompDir
$SeedExe = Join-Path $RepoRoot "bin\hua.exe"
$EntryHua = Join-Path $CompDir "src\main.hua"
$RtDir = Join-Path $CompDir "runtime"
$WorkDir = Join-Path $RepoRoot "build\bootstrap"
$Vcvars = "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"

New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null
$Gen1C = Join-Path $WorkDir "gen1.c"
$Gen1Exe = Join-Path $WorkDir "hua_gen1.exe"
$Gen2C = Join-Path $WorkDir "gen2.c"

& $SeedExe build $EntryHua $Gen1C
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$CmdLine = "call `"$Vcvars`" >nul && cl /nologo /W3 /O2 /std:c11 /I `"$RtDir`" `"$Gen1C`" `"$RtDir\hua_rt.c`" /Fe:`"$Gen1Exe`" /Fo:`"$WorkDir\\`" /link /STACK:16777216"
cmd /c $CmdLine
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& $Gen1Exe build $EntryHua $Gen2C
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$H2 = (Get-FileHash -Algorithm SHA256 $Gen1C).Hash
$H3 = (Get-FileHash -Algorithm SHA256 $Gen2C).Hash
Write-Host "gen1.c SHA256: $H2"
Write-Host "gen2.c SHA256: $H3"
if ($H2 -ne $H3) {
    Write-Error "Fixpoint mismatch between gen1.c and gen2.c!"
    exit 1
}
Write-Host "OK: the compiler reproduces its own output (self-hosting verified)"

if ($Install) {
    Copy-Item $Gen1Exe $SeedExe -Force
    Write-Host "Updated $SeedExe"
}
