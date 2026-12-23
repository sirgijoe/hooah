# A program of many modules links on Windows: the object files do not all fit on one command line (32,767 characters),
# so `hua test` and `hua run` hand them to the compiler in a response file.
$ErrorActionPreference = "Continue"
$root = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)))
$hua = Join-Path $root "hua.ps1"
$T = Join-Path ([System.IO.Path]::GetTempPath()) ("ll." + [guid]::NewGuid().ToString("N").Substring(0, 8))
New-Item -ItemType Directory -Force -Path $T | Out-Null
$origCache = $env:HUA_UNIT_CACHE
$n = 170
try {
    $uses = @(); $sum = @()
    foreach ($i in 1..$n) {
        Set-Content -LiteralPath (Join-Path $T "m$i.hua") -Value "rule one() Int`n    1`nend`n" -Encoding ASCII
        $uses += "use m$i"; $sum += "    t += m$i.one()"
    }
    $entry = ($uses -join "`n") + "`n`nrule total() Int`n    t = 0`n" + ($sum -join "`n") + "`n    t`nend`n>> total() == $n`n"
    Set-Content -LiteralPath (Join-Path $T "entry.hua") -Value $entry -Encoding ASCII
    # a long cache folder, as a project deep in a user's folders has
    $env:HUA_UNIT_CACHE = Join-Path $T ("cache_" + ("x" * 60))
    $o = @(& powershell -NoProfile -ExecutionPolicy Bypass -File $hua test (Join-Path $T "entry.hua") 2>&1 | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0 -or ($o -join "`n") -notmatch "1 examples: 1 passed, 0 failed") {
        Write-Output "FAIL link_long_win: $(($o | Select-Object -First 3) -join ' | ')"; exit 1
    }
    Write-Output "PASS link_long_win"
}
finally {
    if ($null -ne $origCache) { $env:HUA_UNIT_CACHE = $origCache } else { Remove-Item Env:HUA_UNIT_CACHE -ErrorAction SilentlyContinue }
    Remove-Item -Recurse -Force -LiteralPath $T -ErrorAction SilentlyContinue
}
