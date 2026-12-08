# Scores local Ollama models on Val-104 with the CURRENT compiler: 1-shot with repair; add -BestOf4 to also run best-of-4.
# Skips models Ollama doesn't have and results that already exist. Safe to re-run; run it overnight.
#   cd <repo root>; .\score_models.ps1
#   .\score_models.ps1 -Models hooah-qwen3.5:9b-2,hooah-qwen3.5:4b-1 -BestOf4
param(
    [string[]]$Models = @("hooah-qwen3.5:4b-1", "hooah-qwen3.5:4b-2", "hooah-qwen3.5:9b-1", "hooah-qwen3.5:9b-2"),
    [string]$Tag = "fixed",
    [switch]$BestOf4
)
$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Vcvars = "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
$UnslothPy = $env:UNSLOTH_PYTHON
if (-not (Test-Path -LiteralPath $Vcvars)) { Write-Host "Visual Studio build tools not found."; exit 1 }
$Py = $null
$Found = Get-Command python -ErrorAction SilentlyContinue | Where-Object { $_.Source -notlike "*\WindowsApps\*" } | Select-Object -First 1
if ($Found) { $Py = $Found.Source } elseif ($UnslothPy -and (Test-Path -LiteralPath $UnslothPy)) { $Py = $UnslothPy }
if (-not $Py) { Write-Host "No Python found."; exit 1 }
$Have = (& ollama list) -join "`n"
$Out = Join-Path $Root "training\results"
$Val = Join-Path $Root "training\data\hooah_val_2.jsonl"
Set-Location -LiteralPath $Root
$Summary = @()
foreach ($m in $Models) {
    if ($Have -notmatch [regex]::Escape($m)) { Write-Host "SKIP $m (not in Ollama)"; continue }
    $Modes = @(,@("1shot", 1)); if ($BestOf4) { $Modes += ,@("bo4", 4) }
    foreach ($mode in $Modes) {
        $safe = $m -replace "[^A-Za-z0-9._-]+", "_"
        $file = Join-Path $Out ("results_{0}_{1}_{2}.json" -f $Tag, $safe, $mode[0])
        if (Test-Path -LiteralPath $file) { Write-Host "have $file"; continue }
        Write-Host "== $m $($mode[0])  $(Get-Date -Format s)"
        $cmd = "call `"$Vcvars`" >nul && `"$Py`" training\scripts\eval_val104.py --model $m --val-file `"$Val`" --best-of $($mode[1]) --repair 1 --out `"$file`""
        cmd /c $cmd
        if ($LASTEXITCODE -ne 0) { Write-Host "FAILED $m $($mode[0]) (exit $LASTEXITCODE); continuing"; continue }
        if (Test-Path -LiteralPath $file) {
            $s = (Get-Content -Raw -LiteralPath $file | ConvertFrom-Json).stats
            $Summary += ("{0,-24} {1,-6} oracle {2}/{3} (1st try {4}), compile {5}/{6}" -f $m, $mode[0], $s.oracle_pass, $s.oracle_applicable, $s.oracle_pass_s1, $s.c_ok, $s.total)
        }
    }
}
Write-Host "`n=== Val-104 on the current compiler ==="
$Summary | ForEach-Object { Write-Host $_ }
$Summary | Set-Content -LiteralPath (Join-Path $Out "scores_$Tag.txt")
