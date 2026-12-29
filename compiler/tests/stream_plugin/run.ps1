# The stream plugin over real things, Windows twin of run.sh. sys.http has no way to take a test root on Windows, so TLS is fetched by tls.stream only.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$D = Join-Path $Root "plugins\stream\tests"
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
    # every kind twice: the server written by hand in page.hua, and httpd.serve
    foreach ($sk in "serve net", "serve tls", "serve local", "httpd net", "httpd tls", "httpd local") {
        $how, $k = $sk -split " "
        $srv = Start-Process -FilePath $Page -ArgumentList $how, $k, "\\.\pipe\hua-page-$PID" -PassThru -NoNewWindow -RedirectStandardOutput "$T\srv.out" -RedirectStandardError "$T\srv.err"; $null = $srv.Handle
        for ($i = 0; $i -lt 100 -and -not ((Get-Content "$T\srv.out" -ErrorAction SilentlyContinue) -match '^at '); $i++) { Start-Sleep -Milliseconds 100 }
        $at = @(Get-Content "$T\srv.out")[0].Substring(3); $pages = 3
        Run $Page "get $k $at small"; Ok ("$out" -eq $small) "$k, a small page"
        Run $Page "get $k $at big"; Ok ("$out" -eq $big) "$k, 3 MB"
        if ($k -eq "net") { Run $Page "http http://127.0.0.1:$at/big"; Ok ("$out" -eq $big) "sys.http, 3 MB"; $pages = 4 }
        if ($k -eq "tls") { Run $Page "http https://localhost:$at/small"; Ok ($rc -ne 0 -and "$out" -match '^http') "sys.http takes a certificate nobody trusts" }
        if ($how -eq "httpd") {
            Run $Page "put $k $at"; Ok ("$out" -eq $big) "$sk, 3 MB posted"
            $late = Start-Process -FilePath $Page -ArgumentList "late", $k, $at -PassThru -NoNewWindow -RedirectStandardOutput "$T\late.out" -RedirectStandardError "$T\late.err"; $null = $late.Handle
            for ($i = 0; $i -lt 100 -and -not ((Get-Content "$T\srv.out") -contains "holding"); $i++) { Start-Sleep -Milliseconds 50 }
            Start-Sleep -Milliseconds 200; $srv.Refresh(); $a = $srv.TotalProcessorTime.TotalMilliseconds; Start-Sleep -Milliseconds 1300; $srv.Refresh(); $b = $srv.TotalProcessorTime.TotalMilliseconds
            [void]$late.WaitForExit(20000); $out = @(Get-Content "$T\late.out") + @(Get-Content "$T\late.err"); $rc = $late.ExitCode; Oks 1 "$sk, an answer after 2 s"
            Ok ($b - $a -lt 50) "$sk, holding a job for 1.3 s took $($b - $a) ms of processor time"
            $pages += 3
            if ($k -ne "local") { Run $Page "stall $k $at"; Oks 2 "$sk, a client that does not read"; $pages += 2 }
        }
        Run $Page "get $k $at quit"; [void]$srv.WaitForExit(20000)
        $out = @(Get-Content "$T\srv.out") + @(Get-Content "$T\srv.err"); if ($how -eq "httpd") { Ok (@($out -match "^ok an unanswered job").Count -eq 1) "$sk, waiting with a job in hand" }; Ok ($srv.HasExited -and $srv.ExitCode -eq 0 -and $out -contains "served $pages") "the server, $sk"
    }
} finally { $env:HUA_PLUGIN_ROOT = $old; if ($srv -and -not $srv.HasExited) { $srv.Kill() } }
if ($fail -eq 0) { Write-Host "PASS stream_plugin (Windows) ($n checks)" }
exit $fail
