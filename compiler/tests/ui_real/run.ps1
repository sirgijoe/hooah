$ErrorActionPreference = "Stop"
$Here = Split-Path -Parent $MyInvocation.MyCommand.Path
$Root = (Resolve-Path (Join-Path $Here "..\..\..")).Path
$Tmp = Join-Path ([System.IO.Path]::GetTempPath()) ("win_draw_image_" + [System.Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force -Path $Tmp | Out-Null

try {
    $AppExe = Join-Path $Tmp "win_draw_image.exe"
    $CheckExe = Join-Path $Tmp "win_check.exe"
    $CheckC = Join-Path $Here "win_check.c"
    $AppHua = Join-Path $Here "win_draw_image.hua"

    & (Join-Path $Root "hua.cmd") build $AppHua -o $AppExe
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    $EnvCmd = ""
    if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
        $vw = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
        $vs = & $vw -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1
        $vcvars = Join-Path $vs "VC\Auxiliary\Build\vcvars64.bat"
        $EnvCmd = "call `"$vcvars`" >nul && "
    }
    cmd /c "${EnvCmd}cl /nologo /O2 `"$CheckC`" /Fe:`"$CheckExe`" /Fo:`"$Tmp\\`" user32.lib gdi32.lib"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    # every pixel of a real window is the fake window's
    $PixExe = Join-Path $Tmp "pixels.exe"; $PixC = Join-Path $Tmp "pixels_c.exe"
    & (Join-Path $Root "hua.cmd") build (Join-Path $Here "pixels.hua") -o $PixExe
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    cmd /c "${EnvCmd}cl /nologo /O1 `"$Here\pixels.c`" /Fe:`"$PixC`" /Fo:`"$Tmp\\`" user32.lib gdi32.lib"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    cmd /c "`"$PixExe`" dump > `"$Tmp\picture.txt`""
    $show = Start-Process -FilePath $PixExe -ArgumentList "show" -PassThru -NoNewWindow -RedirectStandardOutput "$Tmp\show.txt"
    $null = $show.Handle
    & $PixC "$Tmp\picture.txt"
    $prc = $LASTEXITCODE
    if (-not $show.WaitForExit(60000)) { $show.Kill(); Write-Host "FAIL ui_real: pixels.hua did not end"; exit 1 }
    if ($prc -ne 0) { exit $prc }
    $show2 = Start-Process -FilePath $PixExe -ArgumentList "second" -PassThru -NoNewWindow
    $null = $show2.Handle
    & $PixC "$Tmp\picture.txt"
    $prc = $LASTEXITCODE
    if (-not $show2.WaitForExit(60000)) { $show2.Kill(); Write-Host "FAIL ui_real: pixels.hua second did not end"; exit 1 }
    if ($prc -ne 0) { exit $prc }
    if (-not ((Get-Content "$Tmp\show.txt") -match "^sizes 2")) { Write-Host "FAIL ui_real: pixels.hua: $(Get-Content "$Tmp\show.txt")"; exit 1 }

    # more windows than the 8 there once was room for
    $ManyExe = Join-Path $Tmp "many.exe"
    & (Join-Path $Root "hua.cmd") build (Join-Path $Here "many_windows.hua") -o $ManyExe
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    $many = (& $ManyExe) -join "|"
    if ($many -ne "opened 12|ids 12, chosen 12|closed false, last true|again true") { Write-Host "FAIL ui_real: many_windows.hua: $many"; exit 1 }

    $proc = Start-Process -FilePath $AppExe -PassThru
    try {
        & $CheckExe
        $rc = $LASTEXITCODE
    } finally {
        if (-not $proc.HasExited) {
            $null = $proc.WaitForExit(60000)
            if (-not $proc.HasExited) { $proc.Kill() }
        }
    }
    exit $rc
} finally {
    Remove-Item -Recurse -Force $Tmp -ErrorAction SilentlyContinue
}
