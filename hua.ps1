param(
    [Parameter(Mandatory=$true)][ValidateSet("build","test","run","check")][string]$Command,
    [Parameter(Mandatory=$true)][string]$EntryHua,
    [Parameter(Mandatory=$false)][string]$OutExe = "",
    [switch]$Gui,
    [Parameter(ValueFromRemainingArguments=$true)][string[]]$PassArgs
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$HuaExe = Join-Path $RepoRoot "bin\hua.exe"
$RtDir = Join-Path $RepoRoot "compiler\runtime"
$WorkDir = Join-Path $RepoRoot "build\cli"
if (-not (Test-Path $HuaExe)) {
    Write-Error "Missing $HuaExe."
    exit 1
}
New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null

$EntryAbs = (Resolve-Path $EntryHua).Path
$Stem = [System.IO.Path]::GetFileNameWithoutExtension($EntryAbs)
$Mode = if ($Command -eq "test") { "test" } else { "build" }
$GenC = Join-Path $WorkDir "$Stem.gen.c"

& $HuaExe $Mode $EntryAbs $GenC
if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}
if ($Command -eq "check") {
    Write-Host "OK: $EntryHua checked cleanly"
    exit 0
}

if ($OutExe -eq "") {
    $Suffix = if ($Command -eq "test") { "_test.exe" } else { ".exe" }
    $OutExeAbs = Join-Path $WorkDir "$Stem$Suffix"
} else {
    $OutExeAbs = if ([System.IO.Path]::IsPathRooted($OutExe)) { $OutExe } else { Join-Path (Get-Location) $OutExe }
}

$EntryRaw = Get-Content -Raw -Encoding UTF8 $EntryAbs
$IsGuiBuild = ($Command -eq "build") -and ($Gui -or ($EntryRaw -match "(?m)^\s*use\s+ui\b"))
$LinkExtra = if ($IsGuiBuild) { "/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup" } else { "" }
$Vcvars = "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
$CmdLine = "call `"$Vcvars`" >nul && cl /nologo /W3 /O2 /std:c11 /I `"$RtDir`" `"$GenC`" `"$RtDir\hua_rt.c`" /Fe:`"$OutExeAbs`" /Fo:`"$WorkDir\\`" /link /STACK:16777216 $LinkExtra"
cmd /c $CmdLine
if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}

if ($Command -eq "build") {
    Write-Host "Built: $OutExeAbs"
    exit 0
}

& $OutExeAbs @PassArgs
exit $LASTEXITCODE
