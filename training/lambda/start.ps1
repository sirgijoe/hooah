# start.ps1 - Launch the job line in training\lambda\next-job.txt on Lambda H100
. (Join-Path $PSScriptRoot "common.ps1")
Test-Tools
$ip = Get-LambdaIp

$jf = Join-Path $PSScriptRoot "next-job.txt"
if (-not (Test-Path $jf)) { Fail "next-job.txt not found at $jf (see next-job.txt.example)." }
$line = $null
foreach ($l in (Get-Content $jf)) {
    $t = $l.Trim()
    if ($t -ne "" -and -not $t.StartsWith("#")) { $line = $t; break }
}
if (-not $line) { Fail "next-job.txt has no job line." }
if ($line -notmatch '^[A-Za-z0-9_.,:=/ @+\-]+$') { Fail "Disallowed characters in job line: $line" }

Test-Reachable $ip
$chk = 'if [ -f {0} ] && [ ! -f {1} ]; then echo RUNNING; cat {0}; else echo IDLE; fi' -f $script:RemoteCurrentJob, $script:RemoteDoneMarker
$res = Get-RemoteText $ip $chk
if ($res -match "^RUNNING") {
    Write-Host $res
    Fail "A job is already running."
}

$rc = Invoke-Remote $ip "nohup bash ~/training/job.sh $line > /dev/null 2>&1 < /dev/null &"
if ($rc -ne 0) { Fail "Failed to start job (exit $rc)." }
Add-Content -Path (Join-Path $PSScriptRoot "jobs-history.txt") -Value ("{0}  {1}  {2}" -f (Get-Date -Format "yyyy-MM-dd HH:mm:ss"), $ip, $line) -Encoding ASCII
Write-Host "Started: $line"
Start-Sleep -Seconds 15
Invoke-Remote $ip "bash ~/training/job.sh status" | Out-Null
exit 0
