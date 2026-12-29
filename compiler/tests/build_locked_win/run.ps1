# `hua build` over a program that is running: a plain message and exit 1, no temporary file left behind.
$ErrorActionPreference = "Continue"
$repo = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$dir = Join-Path ([System.IO.Path]::GetTempPath()) ("hua_locked_" + $PID)
New-Item -ItemType Directory -Force -Path $dir | Out-Null
$src = Join-Path $dir "hi.hua"; $exe = Join-Path $dir "hi.exe"
Set-Content -LiteralPath $src -Encoding ascii -Value "rule main(sys)`n    sys.out.print(`"hi`")`nend"
Copy-Item "$env:SystemRoot\System32\PING.EXE" $exe
$p = Start-Process -FilePath $exe -ArgumentList "-n", "600", "127.0.0.1" -PassThru -WindowStyle Hidden
try {
    Start-Sleep -Milliseconds 500
    $out = (& cmd /c "`"$repo\hua.cmd`" build `"$src`" -OutExe `"$exe`" 2>&1" | Out-String)
    $rc = $LASTEXITCODE
    $left = @(Get-ChildItem -LiteralPath $dir -Filter "hi.exe.tmp.*").Count
} finally {
    Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
    $p.WaitForExit()
    Remove-Item -LiteralPath $dir -Recurse -Force -ErrorAction SilentlyContinue
}
if ($rc -ne 1 -or $out -notmatch "if that program is running" -or $left -ne 0) { Write-Host "FAIL build_locked_win rc=$rc left=$left"; Write-Host $out; exit 1 }
Write-Host "PASS build_locked_win"
