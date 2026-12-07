# Rebuilds the Hooah compiler (fixpoint check, installs only if it passes), then runs every compiler test.
# Writes a short summary to build\verify\summary.txt. Does not commit or push anything.
$ErrorActionPreference = "Continue"
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $Root
$Out = Join-Path $Root "build\verify"
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$S = New-Object System.Collections.Generic.List[string]

if (Test-Path "bin\hua.exe") { Copy-Item "bin\hua.exe" "bin\hua.before-fix.exe" -Force }

& "$Root\compiler\rebuild.ps1" -Install *> "$Out\rebuild.txt"
$rb = $LASTEXITCODE
$S.Add("rebuild exit code: $rb")
Get-Content "$Out\rebuild.txt" | Where-Object { $_ -match "OK:|mismatch|SHA256|error" } | ForEach-Object { $S.Add($_) }

if ($rb -eq 0) {
    $reject = @("probes_bad.hua", "unknown_methods.hua", "fails_bare_value.hua", "fails_bare_return.hua")
    $files = @(Get-ChildItem "compiler\tests" -Filter *.hua) + @(Get-ChildItem "compiler\tests\miscompile-tests" -Filter *.hua)
    $pass = 0; $bad = 0
    foreach ($f in $files) {
        if (($reject -contains $f.Name) -or $f.Name.StartsWith("hint_")) {
            $null = & ".\bin\hua.exe" build $f.FullName "$Out\rej.c" 2>&1
            if ($LASTEXITCODE -ne 0) { $pass++; $S.Add("ok   $($f.Name) (rejected, as expected)") }
            else { $bad++; $S.Add("FAIL $($f.Name) was NOT rejected") }
        } else {
            $last = (& ".\hua.cmd" test $f.FullName 2>&1 | Select-Object -Last 1)
            if ("$last" -match "(\d+) examples: (\d+) passed, 0 failed") { $pass++; $S.Add("ok   $($f.Name): $last") }
            else { $bad++; $S.Add("FAIL $($f.Name): $last") }
        }
    }
    $S.Add("TOTAL: $pass ok, $bad failed, of $($files.Count) files")
    $S.Add("hua.exe SHA256: " + (Get-FileHash -Algorithm SHA256 "bin\hua.exe").Hash)
}
$S | Set-Content "$Out\summary.txt"
$S | ForEach-Object { Write-Host $_ }
