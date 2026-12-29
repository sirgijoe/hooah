# The key table on Windows: ui_px_logic.c (the naming rules) and win_keys.c (a real window that gets posted messages only).
# usage: powershell -File compiler\tests\ui_keys\run.ps1 [-Layouts]     -Layouts also loads three other keyboards (CI)
param([switch]$Layouts)
$ErrorActionPreference = "Stop"
$Here = Split-Path -Parent $MyInvocation.MyCommand.Path
$Root = (Resolve-Path (Join-Path $Here "..\..\..")).Path
$Tmp = Join-Path ([System.IO.Path]::GetTempPath()) ("ui_keys_" + [System.Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force -Path $Tmp | Out-Null
$rc = 0
try {
    $EnvCmd = ""
    if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
        $vw = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
        $vs = & $vw -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1
        $EnvCmd = "call `"$(Join-Path $vs "VC\Auxiliary\Build\vcvars64.bat")`" >nul && "
    }
    $rt = Join-Path $Root "compiler\runtime"
    foreach ($t in @(@("ui_px_logic", (Join-Path $Root "compiler\tests\ui_px_logic.c")), @("win_keys", (Join-Path $Here "win_keys.c")))) {
        $exe = Join-Path $Tmp "$($t[0]).exe"
        $with = if ($t[0] -eq "win_keys") { "" } else { "`"$rt\hua_rt.c`"" }     # win_keys.c takes the runtime in itself
        $log = cmd /c "${EnvCmd}cl /nologo /O1 /std:c11 /I `"$rt`" `"$($t[1])`" $with /Fe:`"$exe`" /Fo:`"$Tmp\\`" user32.lib"
        if ($LASTEXITCODE -ne 0) { $log; Write-Host "FAIL $($t[0]) did not build"; $rc = 1; continue }
        $a = if ($Layouts -and $t[0] -eq "win_keys") { "layouts" } else { "all" }
        $p = Start-Process -FilePath $exe -ArgumentList $a -PassThru -NoNewWindow -RedirectStandardOutput "$Tmp\out.txt"
        $null = $p.Handle
        if (-not $p.WaitForExit(60000)) { $p.Kill(); Write-Host "FAIL $($t[0]) hangs (a menu opened?)"; $rc = 1 }
        elseif ($p.ExitCode -ne 0) { $rc = 1 }
        Get-Content "$Tmp\out.txt" -Encoding UTF8
    }
} finally {
    Remove-Item -Recurse -Force $Tmp -ErrorAction SilentlyContinue
}
exit $rc
