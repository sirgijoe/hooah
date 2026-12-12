# fetch.ps1 - Copy logs, results, and optional GGUFs from H100 to training\results\lambda-...
. (Join-Path $PSScriptRoot "common.ps1")
Test-Tools
$ip = Get-LambdaIp
Test-Reachable $ip

$stamp = Get-Date -Format "yyyyMMdd-HHmmss"
$dest = Join-Path $script:RootDir "training\results\lambda-$($script:SshHost)-$stamp"
New-Item -ItemType Directory -Force -Path $dest | Out-Null

foreach ($name in @("results", "logs")) {
    Write-Host "Fetching ~/hooah-train/$name/ ..."
    & scp.exe @($script:ScpArgs) -r "$($script:SshUser)@$($script:SshHost):~/hooah-train/$name" $dest
}

$ff = Join-Path $PSScriptRoot "fetch-models.txt"
if ((Test-Path $ff) -and ((Get-Content -Raw $ff).Trim() -match '^(?i)yes\b')) {
    $modelDest = Join-Path $script:RootDir "training\models"
    New-Item -ItemType Directory -Force -Path $modelDest | Out-Null
    Write-Host "Fetching GGUFs from ~/hooah-train/out/*/gguf/*.gguf ..."
    & scp.exe @($script:ScpArgs) -r "$($script:SshUser)@$($script:SshHost):~/hooah-train/out/*/gguf" $modelDest
}
Write-Host "Fetched to $dest"
Write-Host "REMINDER: terminate the instance in the Lambda dashboard once finished!"
exit 0
