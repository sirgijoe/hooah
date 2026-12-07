# stop-job.ps1 - Stop running remote job (does NOT terminate instance billing)
. (Join-Path $PSScriptRoot "common.ps1")
Test-Tools
$ip = Get-LambdaIp
$rc = Invoke-Remote $ip "bash ~/training/job.sh stop"
Write-Host "Stop requested. Billing continues until you terminate the instance in Lambda."
exit $rc
