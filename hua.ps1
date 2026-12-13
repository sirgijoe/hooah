# Windows launcher:  hua.cmd <check|build|test|run> file.hua [-OutExe out.exe] [-Gui] [-- args for the program]
# Written on Linux, not run on Windows yet. Arguments are parsed by hand from $args (no param block), because the
# PowerShell binder rejects a literal "--" as an ambiguous empty parameter.
# Each run uses its own work directory (removed at the end) and the runtime object is compiled once per
# key (hash of the runtime sources plus the compiler flags) in build\rt\<key>, so concurrent runs never share files.
$ErrorActionPreference = "Stop"
$usage = "usage: hua.cmd <check|build|test|run> file.hua [-OutExe out.exe] [-Gui] [-- args]"
$all = @($args)
if ($all.Count -lt 2) { [Console]::Error.WriteLine($usage); exit 2 }
$Command = $all[0]
if (@("check", "build", "test", "run", "pin") -notcontains $Command) {
    [Console]::Error.WriteLine("hua: unknown command '$Command'"); [Console]::Error.WriteLine($usage); exit 2
}
if ($Command -eq "pin") {   # hua pin <plugin folder>: record the current hash of each file plugin.json lists
    $HuaPin = Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Path) "bin\hua.exe"
    if (-not (Test-Path -LiteralPath $HuaPin)) { [Console]::Error.WriteLine("Missing $HuaPin. Run .\bootstrap.cmd first."); exit 1 }
    if (-not (Test-Path -LiteralPath $all[1] -PathType Container)) { [Console]::Error.WriteLine("hua: no such plugin folder: $($all[1])"); exit 1 }
    & $HuaPin pin (Resolve-Path -LiteralPath $all[1]).Path
    exit $LASTEXITCODE
}
$EntryHua = $all[1]
$OutExe = ""; $Gui = $false; $PassArgs = @()
$i = 2
while ($i -lt $all.Count) {
    $a = [string]$all[$i]
    if ($a -eq "--") { if ($i + 1 -lt $all.Count) { $PassArgs = @($all[($i + 1)..($all.Count - 1)]) }; break }
    elseif ($a -ieq "-OutExe" -or $a -eq "-o") { if ($i + 1 -ge $all.Count) { [Console]::Error.WriteLine("hua: $a needs a file name"); exit 2 }; $OutExe = [string]$all[$i + 1]; $i += 2 }
    elseif ($a -ieq "-Gui") { $Gui = $true; $i++ }
    else { $PassArgs = @($all[$i..($all.Count - 1)]); break }   # no "--": everything left goes to the program
}

$RepoRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$HuaExe = Join-Path $RepoRoot "bin\hua.exe"
$RtDir = Join-Path $RepoRoot "compiler\runtime"
if (-not (Test-Path -LiteralPath $HuaExe)) { [Console]::Error.WriteLine("Missing $HuaExe. Run .\bootstrap.cmd first."); exit 1 }
if (-not (Test-Path -LiteralPath $EntryHua)) { [Console]::Error.WriteLine("hua: no such file: $EntryHua"); exit 1 }

$EntryAbs = (Resolve-Path -LiteralPath $EntryHua).Path
$Stem = [System.IO.Path]::GetFileNameWithoutExtension($EntryAbs)
$Mode = if ($Command -eq "test" -or $Command -eq "check") { "test" } else { "build" }
$Work = Join-Path ([System.IO.Path]::GetTempPath()) ("hua." + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force -Path $Work | Out-Null
$code = 1
try {
  do {
    $GenC = Join-Path $Work "$Stem.gen.c"
    & $HuaExe $Mode $EntryAbs $GenC
    if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE; break }
    if ($Command -eq "check") { Write-Host "OK: $EntryHua checked cleanly"; $code = 0; break }

    $EntryRaw = Get-Content -Raw -Encoding UTF8 -LiteralPath $EntryAbs
    $IsGuiBuild = ($Command -eq "build") -and ($Gui -or ($EntryRaw -match "(?m)^\s*use\s+ui\b"))
    $LinkExtra = if ($IsGuiBuild) { "/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup" } else { "" }

    # keyed runtime object: one compile per (runtime sources + flags)
    $Flags = "/nologo /W3 /O2 /std:c11"
    $sb = New-Object System.Text.StringBuilder
    foreach ($n in "hua_rt.c", "hua_rt.h", "hua_font_data.h", "stb_truetype.h") {
        [void]$sb.Append((Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $RtDir $n)).Hash)
    }
    [void]$sb.Append($Flags)
    $sha = [System.Security.Cryptography.SHA256]::Create()
    $Key = ([System.BitConverter]::ToString($sha.ComputeHash([System.Text.Encoding]::UTF8.GetBytes($sb.ToString()))) -replace "-", "").Substring(0, 16)
    $RtCache = Join-Path $RepoRoot "build\rt\$Key"
    $RtObj = Join-Path $RtCache "hua_rt.obj"
    $NeedRt = -not (Test-Path -LiteralPath $RtObj)
    $RtTmp = Join-Path $Work "rt"
    if ($NeedRt) { New-Item -ItemType Directory -Force -Path $RtTmp | Out-Null }

    $OutAbs = $null
    $Built = Join-Path $Work "$Stem.exe"

    # MSVC environment: an already-open developer shell, else vswhere, else the old fixed path
    $EnvCmd = ""
    if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
        $vcvars = $null
        $vw = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
        if (Test-Path -LiteralPath $vw) {
            $vs = & $vw -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1
            if ($vs) { $vcvars = Join-Path $vs "VC\Auxiliary\Build\vcvars64.bat" }
        }
        if (-not $vcvars -or -not (Test-Path -LiteralPath $vcvars)) { $vcvars = "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" }
        $EnvCmd = "call `"$vcvars`" >nul && "
    }
    $Cmd = $EnvCmd
    if ($NeedRt) { $Cmd += "cl $Flags /c /I `"$RtDir`" `"$RtDir\hua_rt.c`" /Fo:`"$RtTmp\hua_rt.obj`" && " }
    $ObjForLink = if ($NeedRt) { "$RtTmp\hua_rt.obj" } else { $RtObj }
    $Cmd += "cl $Flags /I `"$RtDir`" `"$GenC`" `"$ObjForLink`" /Fe:`"$Built`" /Fo:`"$Work\\`" /link /STACK:268435456 $LinkExtra"
    cmd /c $Cmd
    if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE; break }
    if ($NeedRt) {
        New-Item -ItemType Directory -Force -Path $RtCache | Out-Null
        try { Move-Item -LiteralPath "$RtTmp\hua_rt.obj" -Destination $RtObj -ErrorAction Stop } catch { }   # another run may have won
    }

    if ($Command -eq "build") {
        if ($OutExe -eq "") { New-Item -ItemType Directory -Force -Path (Join-Path $RepoRoot "build\cli") | Out-Null; $OutAbs = Join-Path $RepoRoot "build\cli\$Stem.exe" }
        elseif ([System.IO.Path]::IsPathRooted($OutExe)) { $OutAbs = $OutExe }
        else { $OutAbs = Join-Path (Get-Location) $OutExe }
        $tmpOut = "$OutAbs.tmp.$PID"
        Copy-Item -LiteralPath $Built -Destination $tmpOut -Force
        Move-Item -LiteralPath $tmpOut -Destination $OutAbs -Force
        Write-Host "Built: $OutAbs"
        $code = 0; break
    }
    & $Built @PassArgs
    $code = $LASTEXITCODE
  } while ($false)
}
finally {
    Remove-Item -LiteralPath $Work -Recurse -Force -ErrorAction SilentlyContinue
}
exit $code
