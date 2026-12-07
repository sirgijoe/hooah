# Shared helpers for Hooah Lambda H100 scripts (Windows PowerShell 5.1)
$ErrorActionPreference = "Continue"

$script:RootDir = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
Set-Location $script:RootDir

$script:RemoteCurrentJob = "~/hooah-train/CURRENT_JOB"
$script:RemoteDoneMarker = "~/hooah-train/CURRENT_JOB.done"
$SshOpts = @("-o", "StrictHostKeyChecking=accept-new", "-o", "BatchMode=yes", "-o", "ConnectTimeout=20", "-o", "ServerAliveInterval=30")

function Fail([string]$msg) {
    Write-Host ""
    Write-Host "ERROR: $msg" -ForegroundColor Red
    exit 1
}

function Get-LambdaIp {
    $f = Join-Path $script:RootDir "lambda-ip.txt"
    if (-not (Test-Path $f)) {
        Fail "lambda-ip.txt not found at $f. Launch the H100 instance and paste its IP (one line) there."
    }
    $raw = Get-Content -Raw $f
    if ($null -eq $raw) { Fail "lambda-ip.txt is empty ($f)." }
    $ip = $raw.Trim()
    if ($ip -eq "") { Fail "lambda-ip.txt is empty ($f)." }
    if ($ip -notmatch '^[A-Za-z0-9.\-]+$') { Fail "lambda-ip.txt does not look like an IP or hostname: '$ip'" }
    return $ip
}

function Test-Tools {
    foreach ($t in @("ssh.exe", "scp.exe")) {
        if (-not (Get-Command $t -ErrorAction SilentlyContinue)) {
            Fail "$t not found. Install Windows OpenSSH Client."
        }
    }
}

function Invoke-Remote([string]$ip, [string]$cmd) {
    & ssh.exe @SshOpts "ubuntu@$ip" $cmd | Out-Host
    return $LASTEXITCODE
}

function Get-RemoteText([string]$ip, [string]$cmd) {
    $out = & ssh.exe @SshOpts "ubuntu@$ip" $cmd 2>&1 | ForEach-Object { "$_" }
    $script:LastRemoteExit = $LASTEXITCODE
    return ($out -join "`n")
}

function Test-Reachable([string]$ip) {
    Write-Host "Checking SSH to ubuntu@$ip ..."
    $out = Get-RemoteText $ip "echo ok"
    if ($script:LastRemoteExit -ne 0 -or $out.Trim() -ne "ok") {
        if ($out) { Write-Host $out }
        Fail "Cannot SSH to ubuntu@$ip (exit $script:LastRemoteExit). Wait for boot (~5 min) or check SSH key."
    }
}
