# The stream plugin over real things, Windows twin of run.sh. sys.http has no way to take a test root on Windows, so TLS is fetched by tls.stream only.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$D = Join-Path $Root "compiler\tests\stream_plugin"
$T = Join-Path $Root "build\stream_plugin_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force }
New-Item -ItemType Directory -Force $T | Out-Null
$fail = 0; $n = 0; $old = $env:HUA_PLUGIN_ROOT; $env:HUA_PLUGIN_ROOT = Join-Path $Root "plugins"
function Ok($good, $what) { $script:n++; if (-not $good) { Write-Host "FAIL stream_plugin (Windows): ${what}: $((($script:out) | Where-Object { $_ -notmatch '^ok ' } | Select-Object -First 6) -join ' | ')"; $script:fail = 1 } }
function Run($exe, [string]$line) { $script:out = @(& cmd /c "`"$exe`" $line 2>&1" | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE }
function Oks($count, $what) { Ok ($rc -eq 0 -and @($out | Where-Object { $_ -match '^ok ' }).Count -eq $count -and -not ($out -match '^FAIL')) $what }
$Page = Join-Path $T "page.exe"; $srv = $null
try {
    Run (Join-Path $Root "hua.cmd") "build `"$D\page.hua`" -o `"$Page`""; Ok ($rc -eq 0) "page.hua builds"; if ($rc -ne 0) { exit 1 }
    Run $Page "sum"; $big = "$out"; $small = "11 bytes 3a199f508316040edb15099e7fd5dda38dde76b621e49be0347fcd6b7b03510a"
    Run $Page "memory"; Oks 1 "memory"
    Run $Page "child `"$Page`""; Oks 6 "child"
    Run $Page "slow"; Oks 5 "slow"
    foreach ($k in "net", "tls", "local") {
        $srv = Start-Process -FilePath $Page -ArgumentList "serve", $k, "\\.\pipe\hua-page-$PID" -PassThru -NoNewWindow -RedirectStandardOutput "$T\srv.out" -RedirectStandardError "$T\srv.err"; $null = $srv.Handle
        for ($i = 0; $i -lt 100 -and -not ((Get-Content "$T\srv.out" -ErrorAction SilentlyContinue) -match '^at '); $i++) { Start-Sleep -Milliseconds 100 }
        $at = @(Get-Content "$T\srv.out")[0].Substring(3); $pages = 3
        Run $Page "get $k $at small"; Ok ("$out" -eq $small) "$k, a small page"
        Run $Page "get $k $at big"; Ok ("$out" -eq $big) "$k, 3 MB"
        if ($k -eq "net") { Run $Page "http http://127.0.0.1:$at/big"; Ok ("$out" -eq $big) "sys.http, 3 MB"; $pages = 4 }
        if ($k -eq "tls") { Run $Page "http https://localhost:$at/small"; Ok ($rc -ne 0 -and "$out" -match '^http') "sys.http takes a certificate nobody trusts" }
        Run $Page "get $k $at quit"; [void]$srv.WaitForExit(20000)
        $out = @(Get-Content "$T\srv.out") + @(Get-Content "$T\srv.err"); Ok ($srv.HasExited -and $srv.ExitCode -eq 0 -and $out -contains "served $pages") "the server over $k"
    }
} finally { $env:HUA_PLUGIN_ROOT = $old; if ($srv -and -not $srv.HasExited) { $srv.Kill() } }
if ($fail -eq 0) { Write-Host "PASS stream_plugin (Windows) ($n checks)" }
exit $fail
