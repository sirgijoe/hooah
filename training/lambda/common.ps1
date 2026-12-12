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

# lambda-ip.txt may hold a plain IP/hostname (Lambda: user ubuntu, port 22) or user@host:port for another
# provider (for example root@203.0.113.7:40022 on Runpod or Vast). Get-LambdaIp parses it into
# $script:SshUser / $script:SshHost / $script:SshPort and the ssh/scp argument lists, and returns the text.
$script:SshUser = "ubuntu"
$script:SshHost = ""
$script:SshPort = 22
$script:SshArgs = $SshOpts
$script:ScpArgs = $SshOpts

function Get-LambdaIp {
    $f = Join-Path $script:RootDir "lambda-ip.txt"
    if (-not (Test-Path $f)) {
        Fail "lambda-ip.txt not found at $f. Launch the H100 instance and paste its IP (one line) there."
    }
    $raw = Get-Content -Raw $f
    if ($null -eq $raw) { Fail "lambda-ip.txt is empty ($f)." }
    $ip = $raw.Trim()
    if ($ip -eq "") { Fail "lambda-ip.txt is empty ($f)." }
    $m = [regex]::Match($ip, '^(?:([A-Za-z0-9_.\-]+)@)?([A-Za-z0-9.\-]+)(?::([0-9]{1,5}))?$')
    if (-not $m.Success) { Fail "lambda-ip.txt does not look like an IP, hostname or user@host:port: '$ip'" }
    if ($m.Groups[1].Success) { $script:SshUser = $m.Groups[1].Value } else { $script:SshUser = "ubuntu" }
    $script:SshHost = $m.Groups[2].Value
    if ($m.Groups[3].Success) { $script:SshPort = [int]$m.Groups[3].Value } else { $script:SshPort = 22 }
    $script:SshArgs = @($SshOpts) + @("-p", "$($script:SshPort)")
    $script:ScpArgs = @($SshOpts) + @("-P", "$($script:SshPort)")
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
    & ssh.exe @($script:SshArgs) "$($script:SshUser)@$($script:SshHost)" $cmd | Out-Host
    return $LASTEXITCODE
}

function Get-RemoteText([string]$ip, [string]$cmd) {
    $out = & ssh.exe @($script:SshArgs) "$($script:SshUser)@$($script:SshHost)" $cmd 2>&1 | ForEach-Object { "$_" }
    $script:LastRemoteExit = $LASTEXITCODE
    return ($out -join "`n")
}

function Test-Reachable([string]$ip) {
    Write-Host "Checking SSH to $($script:SshUser)@$($script:SshHost):$($script:SshPort) ..."
    $out = Get-RemoteText $ip "echo ok"
    if ($script:LastRemoteExit -ne 0 -or $out.Trim() -ne "ok") {
        if ($out) { Write-Host $out }
        Fail "Cannot SSH to $($script:SshUser)@$($script:SshHost):$($script:SshPort) (exit $script:LastRemoteExit). Wait for boot (~5 min) or check SSH key."
    }
}
