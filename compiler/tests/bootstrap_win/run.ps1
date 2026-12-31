# A1: bootstrap.cmd from a plain prompt (cl.exe not on PATH) in a clean copy must build a working bin\hua.exe,
# and missing hua.c must report missing hua.c.
$ErrorActionPreference = "Stop"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$T = Join-Path ([System.IO.Path]::GetTempPath()) ("bootstrap_win." + [guid]::NewGuid().ToString("N"))
$fail = 0
function Bad($m) { Write-Host "FAIL bootstrap_win: $m"; $script:fail = 1 }

try {
    New-Item -ItemType Directory -Force -Path (Join-Path $T "compiler\bootstrap"), (Join-Path $T "compiler\runtime"), (Join-Path $T "compiler\tests"), (Join-Path $T "tools") | Out-Null
    Copy-Item -LiteralPath (Join-Path $Root "tools\hua_launcher.c") -Destination (Join-Path $T "tools\hua_launcher.c")
    Copy-Item -LiteralPath (Join-Path $Root "bootstrap.cmd") -Destination (Join-Path $T "bootstrap.cmd")
    Copy-Item -LiteralPath (Join-Path $Root "compiler\bootstrap\hua.c") -Destination (Join-Path $T "compiler\bootstrap\hua.c")
    Copy-Item -Path (Join-Path $Root "compiler\runtime\*") -Destination (Join-Path $T "compiler\runtime") -Recurse
    Copy-Item -LiteralPath (Join-Path $Root "compiler\tests\hello_basic.hua") -Destination (Join-Path $T "compiler\tests\hello_basic.hua")

    # Strip any VS / cl.exe directory from PATH so bootstrap.cmd must discover MSVC via vswhere
    $cleanPath = (@($env:PATH -split ';' | Where-Object { $_ -and $_ -notmatch '(?i)Visual Studio|VC\\Tools|MSVC|Windows Kits' }) -join ';')
    $savedPath = $env:PATH
    $env:PATH = $cleanPath
    try {
        $out = Join-Path $T "boot.out"
        $err = Join-Path $T "boot.err"
        Push-Location -LiteralPath $T
        & cmd /d /c ".\bootstrap.cmd >`"$out`" 2>`"$err`""
        $rc = $LASTEXITCODE
        Pop-Location
        if ($rc -ne 0) {
            Bad "bootstrap.cmd exited $rc without cl on PATH: $(Get-Content -LiteralPath $err -Raw)"
        } elseif (-not (Test-Path -LiteralPath (Join-Path $T "bin\hua.exe"))) {
            Bad "bin\hua.exe was not created"
        } elseif (-not (Test-Path -LiteralPath (Join-Path $T "hua.exe"))) {
            Bad "the hua.exe launcher was not created"
        } else {
            $ver = (& (Join-Path $T "bin\hua.exe") version 2>&1) -join ""
            if ($LASTEXITCODE -ne 0 -or $ver -notmatch '^hua ') { Bad "built bin\hua.exe version failed ($LASTEXITCODE): $ver" }
        }
        # Missing seed must report missing hua.c
        Remove-Item -LiteralPath (Join-Path $T "compiler\bootstrap\hua.c") -Force
        Push-Location -LiteralPath $T
        & cmd /d /c ".\bootstrap.cmd >`"$out`" 2>`"$err`""
        $rc2 = $LASTEXITCODE
        Pop-Location
        $errTxt = Get-Content -LiteralPath $err -Raw
        if ($rc2 -eq 0 -or $errTxt -notmatch 'missing compiler\\bootstrap\\hua\.c') {
            Bad "missing seed check failed (rc=$rc2): $errTxt"
        }
    } finally {
        $env:PATH = $savedPath
    }
} finally {
    Remove-Item -LiteralPath $T -Recurse -Force -ErrorAction SilentlyContinue
}
if ($fail -eq 0) { Write-Host "PASS bootstrap_win" } else { exit 1 }
