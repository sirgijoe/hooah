# Windows twin of run.sh: trimming the build caches keeps what was used in the last 10 minutes. Runs in a private copy.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$T = Join-Path $env:TEMP ("cache_keep_" + [guid]::NewGuid().ToString("N").Substring(0, 8))
New-Item -ItemType Directory -Force "$T\compiler", "$T\build\plug" | Out-Null
Copy-Item -Recurse "$Root\bin", "$Root\tools" "$T\"
Copy-Item -Recurse "$Root\compiler\runtime" "$T\compiler\"
Copy-Item "$Root\hua.ps1", "$Root\hua.cmd" "$T\"
1..40 | ForEach-Object { New-Item -ItemType Directory "$T\build\plug\fresh-$_" | Out-Null; $d = New-Item -ItemType Directory "$T\build\plug\stale-$_"; $d.LastWriteTime = [datetime]"2020-01-01" }
Set-Content -LiteralPath "$T\p.hua" -Value "rule main(sys)`n    sys.print(`"ok`")`nend" -Encoding ascii
$out = @(& cmd /c "`"$T\hua.cmd`" run `"$T\p.hua`" 2>&1")
$rc = $LASTEXITCODE
$fresh = @(Get-ChildItem "$T\build\plug" -Filter "fresh-*").Count
$stale = @(Get-ChildItem "$T\build\plug" -Filter "stale-*").Count
Remove-Item -LiteralPath $T -Recurse -Force -ErrorAction SilentlyContinue
if ($rc -ne 0) { Write-Output "FAIL cache_keep: the program did not run: $out"; exit 1 }
if ($fresh -ne 40) { Write-Output "FAIL cache_keep: only $fresh of 40 entries in use survived the trim"; exit 1 }
if ($stale -ne 0) { Write-Output "FAIL cache_keep: $stale old entries were not trimmed"; exit 1 }
Write-Output "PASS cache_keep (2 checks)"
