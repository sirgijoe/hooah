param(
    [switch]$Install,
    [switch]$UpdateSeed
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

function Get-Sha256Hex([string]$Path) {
    $sha = [System.Security.Cryptography.SHA256]::Create()
    try {
        $fs = [System.IO.File]::OpenRead($Path)
        try { return ([System.BitConverter]::ToString($sha.ComputeHash($fs))).Replace("-", "") }
        finally { $fs.Dispose() }
    } finally {
        $sha.Dispose()
    }
}

# Stage 0 is built from the committed seed (compiler\bootstrap\hua.c), like bootstrap.sh does, so a compiler change never depends on the installed bin\hua.exe being current.
$SeedLine = "${EnvCmd}cl /nologo /W3 /O2 /std:c11 /I `"$RtDir`" `"$SeedC`" `"$RtDir\hua_rt.c`" /Fe:`"$SeedExe`" /Fo:`"$WorkDir\\`" /link /STACK:268435456"
cmd /c $SeedLine
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& $SeedExe build $EntryHua $Gen1C
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

# When gen1.c is the seed byte for byte, compiling it would build the compiler just built from the seed: copy that one (as bootstrap.sh does).
if ((Get-Sha256Hex $Gen1C) -eq (Get-Sha256Hex $SeedC)) {
    Write-Host "gen1.c is identical to the C seed: reusing the compiler built from it"
    Copy-Item -LiteralPath $SeedExe -Destination $Gen1Exe -Force
}
else {
    $CmdLine = "${EnvCmd}cl /nologo /W3 /O2 /std:c11 /I `"$RtDir`" `"$Gen1C`" `"$RtDir\hua_rt.c`" /Fe:`"$Gen1Exe`" /Fo:`"$WorkDir\\`" /link /STACK:268435456"
    cmd /c $CmdLine
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

& $Gen1Exe build $EntryHua $Gen2C
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

# UNTESTED-WIN: the second round below was written on Linux and has not run on Windows.
# After a code generator change gen1.c (made by the old code generator) and gen2.c (made by the new one) legitimately differ.
# That used to need a manual second pass; this script now does it: it builds gen2.c, runs it to make gen3.c, and the fixpoint is gen2.c == gen3.c.
$H2 = Get-Sha256Hex $Gen1C
$H3 = Get-Sha256Hex $Gen2C
Write-Host "gen1.c SHA256: $H2"
Write-Host "gen2.c SHA256: $H3"
$Final = $Gen1Exe
if ($H2 -ne $H3) {
    Write-Host "gen1.c and gen2.c differ: the code generator changed. Building a second round (gen2 -> gen3)."
    $Gen2Exe = Join-Path $WorkDir "hua_gen2.exe"
    $Gen3C = Join-Path $WorkDir "gen3.c"
    $Cmd2 = "${EnvCmd}cl /nologo /W3 /O2 /std:c11 /I `"$RtDir`" `"$Gen2C`" `"$RtDir\hua_rt.c`" /Fe:`"$Gen2Exe`" /Fo:`"$WorkDir\\`" /link /STACK:268435456"
    cmd /c $Cmd2
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & $Gen2Exe build $EntryHua $Gen3C
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    $H4 = Get-Sha256Hex $Gen3C
    Write-Host "gen3.c SHA256: $H4"
    if ($H3 -ne $H4) {
        Write-Error "Fixpoint mismatch between gen2.c and gen3.c!"
        exit 1
    }
    $Final = $Gen2Exe
}
$SeedSha = Get-Sha256Hex $SeedC
if ($SeedSha -ne $H3) {
    if ($UpdateSeed) {
        Copy-Item -LiteralPath $Gen2C -Destination $SeedC -Force
        $NewSeedSha = Get-Sha256Hex $SeedC
        if ($NewSeedSha -ne $H3) {
            Write-Error "Seed copy verification failed: $NewSeedSha != $H3"
            exit 1
        }
        Write-Host "Updated the seed $SeedC (SHA256 matches gen2.c: $H3)"
    } else {
        Write-Host "The committed seed ($SeedSha) differs from gen2.c ($H3). Run rebuild.ps1 -UpdateSeed to refresh it."
    }
}
Write-Host "OK: the compiler reproduces its own output (self-hosting verified)"

if ($Install) {
    Copy-Item -LiteralPath $Final -Destination $InstalledExe -Force
    Write-Host "Updated $InstalledExe"
    $Launcher = Join-Path $RepoRoot "hua.exe"
    $LauncherC = Join-Path $RepoRoot "tools\hua_launcher.c"
    cmd /c "${EnvCmd}cl /nologo /W3 /O2 /D_CRT_SECURE_NO_WARNINGS `"$LauncherC`" /Fe:`"$Launcher`" /Fo:`"$WorkDir\\`""
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Write-Host "Updated $Launcher"
}
