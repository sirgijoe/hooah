# setup.ps1 - Upload clean Hooah compiler, scripts, and data to H100 and run setup.sh
. (Join-Path $PSScriptRoot "common.ps1")
Test-Tools
$ip = Get-LambdaIp
Write-Host "Lambda IP: $ip"
Test-Reachable $ip

$req = @(
    "training\scripts\train.py",
    "training\data\hooah_train_4.jsonl",
    "training\data\hooah_train_5.jsonl",
    "training\data\hooah_train_6.jsonl",
    "training\data\hooah_val_2.jsonl",
    "compiler\bootstrap\hua.c",
    "compiler\runtime\hua_rt.h",
    "compiler\runtime\hua_rt.c",
    "docs\FM.md"
)
foreach ($p in $req) {
    if (-not (Test-Path (Join-Path $script:RootDir $p))) { Fail "Missing required file: $p" }
}

$rc = Invoke-Remote $ip "mkdir -p ~/training ~/hooah-train/data ~/hooah/bin ~/hooah/build/bootstrap ~/hooah/compiler/src ~/hooah/compiler/runtime ~/hooah/compiler/tests ~/hooah/docs"
if ($rc -ne 0) { Fail "Remote mkdir failed (exit $rc)." }

Write-Host "Uploading training scripts and H100 runner..."
$scripts = @(Get-ChildItem (Join-Path $script:RootDir "training\scripts") -File -Filter "*.py" | ForEach-Object { $_.FullName })
$lambdaFiles = @(
    (Join-Path $PSScriptRoot "setup.sh"),
    (Join-Path $PSScriptRoot "job.sh"),
    (Join-Path $PSScriptRoot "run.sh")
)
& scp.exe @($script:ScpArgs) @scripts @lambdaFiles "$($script:SshUser)@$($script:SshHost):~/training/"
if ($LASTEXITCODE -ne 0) { Fail "scp of training scripts failed." }

Write-Host "Uploading Hooah compiler sources, C11 runtime, and FM.md..."
& scp.exe @($script:ScpArgs) "compiler\bootstrap\hua.c" "$($script:SshUser)@$($script:SshHost):~/hooah/build/bootstrap/"
if ($LASTEXITCODE -ne 0) { Fail "scp hua.c failed." }
$srcHua = @(Get-ChildItem (Join-Path $script:RootDir "compiler\src") -File -Filter "*.hua" | ForEach-Object { $_.FullName })
& scp.exe @($script:ScpArgs) @srcHua "$($script:SshUser)@$($script:SshHost):~/hooah/compiler/src/"
if ($LASTEXITCODE -ne 0) { Fail "scp compiler/src failed." }
$rtHeaders = @(Get-ChildItem (Join-Path $script:RootDir "compiler\runtime") -File -Filter "*.h" | ForEach-Object { $_.FullName })
& scp.exe @($script:ScpArgs) @rtHeaders "compiler\runtime\hua_rt.c" "$($script:SshUser)@$($script:SshHost):~/hooah/compiler/runtime/"
if ($LASTEXITCODE -ne 0) { Fail "scp compiler/runtime failed." }
& scp.exe @($script:ScpArgs) "compiler\tests\capabilities.hua" "$($script:SshUser)@$($script:SshHost):~/hooah/compiler/tests/"
& scp.exe @($script:ScpArgs) "docs\FM.md" "$($script:SshUser)@$($script:SshHost):~/hooah/docs/"

Write-Host "Uploading datasets (train_4, train_3, val_2)..."
$dataFiles = @("training\data\hooah_train_4.jsonl", "training\data\hooah_train_5.jsonl", "training\data\hooah_train_6.jsonl", "training\data\hooah_val_2.jsonl")
if (Test-Path (Join-Path $script:RootDir "training\data\hooah_train_3.jsonl")) {
    $dataFiles += "training\data\hooah_train_3.jsonl"
}
& scp.exe @($script:ScpArgs) @dataFiles "$($script:SshUser)@$($script:SshHost):~/hooah-train/data/"
if ($LASTEXITCODE -ne 0) { Fail "scp datasets failed." }

Write-Host "Running remote setup.sh (Unsloth, vLLM, and native Linux hua compiler)..."
$rc = Invoke-Remote $ip "sed -i 's/\r$//' ~/training/*.sh && bash ~/training/setup.sh"
if ($rc -ne 0) { Fail "Remote setup.sh failed (exit $rc)." }

$stamp = "setup ok {0} {1}" -f (Get-Date -Format "yyyy-MM-dd HH:mm:ss"), $ip
Set-Content -Path (Join-Path $PSScriptRoot "state.txt") -Value $stamp -Encoding ASCII
Write-Host ""
Write-Host $stamp -ForegroundColor Green
Write-Host "REMINDER: billing continues until you TERMINATE the instance in the Lambda dashboard."
exit 0
