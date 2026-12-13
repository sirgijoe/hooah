param(
    [switch]$Install
)

$ErrorActionPreference = "Stop"
$CompDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = Split-Path -Parent $CompDir
$InstalledExe = Join-Path $RepoRoot "bin\hua.exe"
$SeedC = Join-Path $CompDir "bootstrap\hua.c"
$SeedExe = Join-Path $RepoRoot "build\bootstrap\hua_seed.exe"
$EntryHua = Join-Path $CompDir "src\main.hua"
$RtDir = Join-Path $CompDir "runtime"
$WorkDir = Join-Path $RepoRoot "build\bootstrap"

# MSVC environment, same order as hua.ps1 and bootstrap.cmd: an already-open developer shell (cl on PATH), else vswhere.
$EnvCmd = ""
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $Vcvars = $null
    $vw = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path -LiteralPath $vw) {
        $vs = & $vw -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1
        if ($vs) { $Vcvars = Join-Path $vs "VC\Auxiliary\Build\vcvars64.bat" }
    }
    if (-not $Vcvars -or -not (Test-Path -LiteralPath $Vcvars)) {
        [Console]::Error.WriteLine("rebuild: MSVC not found. Install Visual Studio Build Tools (C++ workload) or run this from an x64 Native Tools prompt.")
        exit 1
    }
    $EnvCmd = "call `"$Vcvars`" >nul && "
}

New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null
$Gen1C = Join-Path $WorkDir "gen1.c"
$Gen1Exe = Join-Path $WorkDir "hua_gen1.exe"
$Gen2C = Join-Path $WorkDir "gen2.c"

# Stage 0 is built from the committed seed (compiler\bootstrap\hua.c), like bootstrap.sh does, so a compiler change never depends on the installed bin\hua.exe being current.
$SeedLine = "${EnvCmd}cl /nologo /W3 /O2 /std:c11 /I `"$RtDir`" `"$SeedC`" `"$RtDir\hua_rt.c`" /Fe:`"$SeedExe`" /Fo:`"$WorkDir\\`" /link /STACK:268435456"
cmd /c $SeedLine
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& $SeedExe build $EntryHua $Gen1C
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$CmdLine = "${EnvCmd}cl /nologo /W3 /O2 /std:c11 /I `"$RtDir`" `"$Gen1C`" `"$RtDir\hua_rt.c`" /Fe:`"$Gen1Exe`" /Fo:`"$WorkDir\\`" /link /STACK:268435456"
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
    Copy-Item -LiteralPath $Gen1Exe -Destination $InstalledExe -Force
    Write-Host "Updated $InstalledExe"
}
