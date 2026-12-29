# sys.local on named pipes, Windows twin of run.sh.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$Hua = Join-Path $Root "hua.cmd"
$D = Join-Path $Root "compiler\tests\local_socks"
$T = Join-Path $Root "build\local_socks_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force }
New-Item -ItemType Directory -Force $T | Out-Null
$fail = 0; $n = 0
function Ok($good, $what) { $script:n++; if (-not $good) { Write-Host "FAIL local_socks (Windows): ${what}: $((($script:out) | Where-Object { $_ -notmatch '^ok ' } | Select-Object -First 6) -join ' | ')"; $script:fail = 1 } }
function Run($exe, [string]$line) { $script:out = @(& cmd /c "`"$exe`" $line 2>&1" | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE }
function Oks($count, $what) { Ok ($rc -eq 0 -and @($out | Where-Object { $_ -match '^ok ' }).Count -eq $count -and -not ($out -match '^FAIL')) $what }
$Real = Join-Path $T "real.exe"; $short = "hua-lsock-$PID"; $Name = "\\.\pipe\$short"
Run $Hua "build `"$D\real.hua`" -o `"$Real`""; Ok ($rc -eq 0) "real.hua builds"; if ($rc -ne 0) { exit 1 }
foreach ($p in @("service", 3), @("all", 16), @("names", 20), @("bulk", 6), @("many", 2), @("left", 2)) { Run $Real "$($p[0]) $Name `"$Real`""; Oks $p[1] $p[0] }
Run $Real "mixed x"; Ok (($out -join "`n").Contains("fault[R814]") -and ($out -join "`n").Contains("cannot watch a fake local socket")) "a fake in the real loop"

# who may open the pipe: its owner and nobody else; and a second program cannot take the name
$p = Start-Process -FilePath $Real -ArgumentList "hold", $Name -PassThru -NoNewWindow -RedirectStandardOutput "$T\hold.out" -RedirectStandardError "$T\hold.err"; $null = $p.Handle
for ($i = 0; $i -lt 100 -and -not ((Get-Content "$T\hold.out" -ErrorAction SilentlyContinue) -contains "ready"); $i++) { Start-Sleep -Milliseconds 100 }
Run $Real "hold $Name"; Ok ($rc -ne 0 -and "$out" -match "the name is already in use") "a second program on the same name"
$c = New-Object System.IO.Pipes.NamedPipeClientStream(".", $short, [System.IO.Pipes.PipeDirection]::InOut)
try {
    $c.Connect(3000)
    $acl = $c.GetAccessControl(); $me = [System.Security.Principal.WindowsIdentity]::GetCurrent().User
    $rules = @($acl.GetAccessRules($true, $true, [System.Security.Principal.SecurityIdentifier])); $out = @($acl.GetSecurityDescriptorSddlForm("All"))
    Ok ($rules.Count -eq 1 -and $rules[0].IdentityReference -eq $me -and $acl.GetOwner([System.Security.Principal.SecurityIdentifier]) -eq $me) "the pipe is for its owner only"
} catch { $out = @("$_"); Ok $false "connecting to the pipe" } finally { $c.Dispose() }
[void]$p.WaitForExit(20000); Ok ($p.HasExited -and $p.ExitCode -eq 0) "hold ends after its client"

# waiting costs no processor time
$p = Start-Process -FilePath $Real -ArgumentList "idle", $Name, "4000" -PassThru -NoNewWindow -RedirectStandardOutput "$T\idle.out" -RedirectStandardError "$T\idle.err"; $null = $p.Handle
for ($i = 0; $i -lt 100 -and -not ((Get-Content "$T\idle.err" -ErrorAction SilentlyContinue) -contains "idle from here"); $i++) { Start-Sleep -Milliseconds 100 }
Start-Sleep -Milliseconds 300
$p.Refresh(); $a = $p.TotalProcessorTime.TotalMilliseconds; Start-Sleep -Seconds 2; $p.Refresh(); $b = $p.TotalProcessorTime.TotalMilliseconds
[void]$p.WaitForExit(20000); $out = @(Get-Content "$T\idle.out"); $rc = $p.ExitCode; Oks 1 "idle"
Ok ($b - $a -lt 1) "idle for 2 s took $($b - $a) ms of processor time"
if ($fail -eq 0) { Write-Host "PASS local_socks (Windows) ($n checks)" }
exit $fail
