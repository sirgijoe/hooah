# Checks tools/ci_status.ps1 against stand-in GitHub answers (no network).
# Run: powershell -NoProfile -ExecutionPolicy Bypass -File tools\test_ci_status.ps1
# Prints `PASS ci_status` or one FAIL line per broken check; exit 1 when any failed.
$global:ciAgents = @()
# a function is found before the cmdlet of the same name; arrays go out as one object, as Windows PowerShell 5.1 does
function global:Invoke-RestMethod {
    param($Uri, $Headers, $TimeoutSec)
    $global:ciAgents += $Headers["User-Agent"]
    $job = { param($id, $name, $conclusion, $step) @{ status = "completed"; conclusion = $conclusion; name = $name; html_url = "u$id"; check_run_url = "check/$id"; steps = @(@{ name = "checkout"; conclusion = "success" }, @{ name = $step; conclusion = "failure" }) } }
    if ($Uri -like "*/actions/runs?*") { $a = @{ workflow_runs = @(@{ name = "CI"; run_number = 7; status = "completed"; conclusion = "failure"; jobs_url = "jobs" }) } }
    elseif ($Uri -like "jobs*") { $a = @{ jobs = @((& $job 1 "linux" "failure" "gate"), (& $job 2 "mac" "cancelled" "none"), (& $job 3 "win" "success" "none")) } }
    elseif ($Uri -like "check/1/*") { $a = @(@{ annotation_level = "failure"; title = "sha"; message = "first error" }, @{ annotation_level = "warning"; title = "w"; message = "a warning" }, @{ annotation_level = "failure"; title = "cell"; message = "second error" }) }
    else { $a = @(@{ annotation_level = "failure"; title = ""; message = "The job was not acquired by Runner of type hosted even after multiple attempts" }) }
    Write-Output -NoEnumerate (ConvertFrom-Json (ConvertTo-Json -Depth 6 -InputObject $a))
}
$out = @(& (Join-Path $PSScriptRoot "ci_status.ps1") -Sha ("a" * 40) -Repo o/r)
$rc = $LASTEXITCODE
Remove-Item function:Invoke-RestMethod
$text = $out -join "`n"
$script:bad = 0
function Check($ok, $what) { if (-not $ok) { Write-Output "FAIL ci_status: $what"; $script:bad = 1 } }
Check ($rc -eq 1) "exit $rc, want 1"
Check ($out -contains "  failure: linux  [gate]  u1") "no line for the failed job with its step"
Check ($out -contains "    sha: first error") "first annotation missing"
Check ($out -contains "    cell: second error") "second annotation missing"
Check ($text -notmatch "a warning") "a warning is shown as an error"
Check ($text -match "cancelled, no runner took it \(nothing ran\): mac") "the job no runner took is not labelled"
Check ($text -notmatch "win ") "a green job is listed"
Check ($out -contains "CI: FAIL (2 job(s), 1 of them never got a runner)") "summary is: $($out[-1])"
Check (@($global:ciAgents | Where-Object { $_ -ne "ci-status-check" }).Count -eq 0 -and $global:ciAgents.Count) "User-Agent is $($global:ciAgents -join ',')"
if ($script:bad) { Write-Output $out; exit 1 }
Write-Output "PASS ci_status"
exit 0
