# What GitHub's workflows say about one commit: each run, each job that is not green, and the error lines of a failed one.
# Uses the public API, so it needs no sign-in (GitHub allows 60 calls an hour that way; set GITHUB_TOKEN for more).
# Usage: powershell -File tools\ci_status.ps1 [-Sha <commit>] [-Repo owner/name] [-Wait <minutes>]
# Without -Sha: the commit of origin/main. Without -Repo: taken from the origin remote.
# Exit 0: every run passed. 1: a job failed. 2: not finished yet, no runs found, or GitHub could not be asked.
param([string]$Sha, [string]$Repo, [ValidateRange(0, 120)][int]$Wait = 0)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
try {
    if (-not $Repo) {
        $url = "$(git -C $root remote get-url origin)"
        if ($url -notmatch 'github\.com[:/]+([^/]+/[^/]+?)(\.git)?/?$') { Write-Output "ci_status: origin is not a GitHub repository; pass -Repo owner/name"; exit 2 }
        $Repo = $Matches[1]
    }
    if (-not $Sha) { $Sha = "origin/main" }
    $full = "$(git -C $root rev-parse --verify --quiet "$Sha^{commit}")"
    if (-not $full) { if ($Sha -notmatch '^[0-9a-f]{40}$') { Write-Output "ci_status: unknown commit ``$Sha``"; exit 2 }; $full = $Sha }
    $head = @{ "User-Agent" = "ci-status"; "Accept" = "application/vnd.github+json" }
    if ($env:GITHUB_TOKEN) { $head["Authorization"] = "Bearer $env:GITHUB_TOKEN" }
    function Get-Api($u) { Invoke-RestMethod -Uri $u -Headers $head -TimeoutSec 30 }
    $until = (Get-Date).AddMinutes($Wait)
    while ($true) {
        $runs = @((Get-Api "https://api.github.com/repos/$Repo/actions/runs?head_sha=$full&per_page=50").workflow_runs)
        $busy = @($runs | Where-Object { $_.status -ne "completed" })
        if (($runs.Count -and -not $busy.Count) -or (Get-Date) -ge $until) { break }
        Start-Sleep -Seconds 120
    }
    if (-not $runs.Count) { Write-Output "ci_status: no runs for $full"; exit 2 }
    $failed = 0; $pending = 0
    foreach ($r in $runs) {
        $state = $r.status; if ($r.conclusion) { $state = $r.conclusion }
        Write-Output "$($r.name) #$($r.run_number): $state"
        if ($state -eq "success") { continue }
        foreach ($j in (Get-Api $r.jobs_url).jobs) {
            if ($j.status -ne "completed") { $pending++; Write-Output "  running: $($j.name)"; continue }
            if ($j.conclusion -eq "success" -or $j.conclusion -eq "skipped") { continue }
            $failed++
            $step = (@($j.steps | Where-Object { $_.conclusion -eq "failure" }) | ForEach-Object { $_.name }) -join "; "
            Write-Output "  $($j.conclusion): $($j.name)  [$step]  $($j.html_url)"
            foreach ($a in @(Get-Api "$($j.check_run_url)/annotations")) {
                if ($a.annotation_level -eq "failure") { Write-Output "    $($a.title): $($a.message)" }
            }
        }
    }
    if ($failed) { Write-Output "CI: FAIL ($failed job(s))"; exit 1 }
    if ($pending -or $busy.Count) { Write-Output "CI: PENDING"; exit 2 }
    Write-Output "CI: PASS"; exit 0
} catch {
    Write-Output "ci_status: could not ask GitHub: $($_.Exception.Message)"; exit 2
}
