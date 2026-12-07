# status.ps1 - Check remote H100 job status and GPU utilization
. (Join-Path $PSScriptRoot "common.ps1")
Test-Tools
$ip = Get-LambdaIp
$rc = Invoke-Remote $ip "bash ~/training/job.sh status"
Write-Host ""
Write-Host "REMINDER: billing continues until you TERMINATE the instance in the Lambda dashboard."
exit $rc
