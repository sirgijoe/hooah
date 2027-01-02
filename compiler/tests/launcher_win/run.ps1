# M0 Windows launcher regression suite: stdout capture, redirection, and hostile argument forwarding.
$ErrorActionPreference = "Stop"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$HuaPs1 = Join-Path $Root "hua.ps1"
$Work = Join-Path $Root "build\launcher_win"
if (Test-Path -LiteralPath $Work) { Remove-Item -LiteralPath $Work -Recurse -Force }
New-Item -ItemType Directory -Force -Path $Work | Out-Null

$prog = Join-Path $Work "echo_args.hua"
@'
rule main(sys)
    sys.print("line1")
    sys.print("args:" + sys.args.join("|"))
    sys.warn("stderr_msg")
end
'@ | Set-Content -LiteralPath $prog -Encoding UTF8

$fail = 0
$n = 0
function Check($cond, $msg) {
    $script:n++
    if (-not $cond) {
        Write-Host "FAIL launcher_win: $msg"
        $script:fail = 1
    }
}

# 1. Pipeline capture ($x = & hua.ps1 run ...)
$cap = @(& $HuaPs1 run $prog -- A --allow-slow B 2>$null)
Check ($LASTEXITCODE -eq 0) "capture exit code ($LASTEXITCODE)"
Check ($cap.Count -eq 2 -and $cap[0] -ceq "line1" -and $cap[1] -ceq "args:A|--allow-slow|B") "capture + --allow-slow preservation (got: $($cap -join ';'))"

# 2. File redirection (> out.txt)
$outFile = Join-Path $Work "out.txt"
& $HuaPs1 run $prog -- X --timings --strict -v Y > $outFile 2>$null
$fbytes = (Get-Item -LiteralPath $outFile).Length
$flines = @(Get-Content -LiteralPath $outFile)
Check ($fbytes -gt 0) "redirect file non-empty ($fbytes bytes)"
Check ($flines.Count -eq 2 -and $flines[1] -ceq "args:X|--timings|--strict|-v|Y") "redirect + launcher-flag preservation (got: $($flines -join ';'))"

# 3. Hostile args: empty string, embedded quote, spaces, ampersand
$cap2 = @(& $HuaPs1 run $prog -- "" 'a"b' 'hello world' 'nofile&ver.hua' 2>$null)
Check ($LASTEXITCODE -eq 0) "hostile args exit code ($LASTEXITCODE)"
Check ($cap2.Count -eq 2 -and $cap2[1] -ceq 'args:|a"b|hello world|nofile&ver.hua') "hostile args exact (got: $($cap2 -join ';'))"

# 4. UTF-8 stdout capture
$uprog = Join-Path $Work "utf8.hua"
[System.IO.File]::WriteAllText($uprog, "rule main(sys)`n    sys.print(`"café 日本語`")`nend`n", (New-Object System.Text.UTF8Encoding($false)))
$ucap = @(& $HuaPs1 run $uprog)
Check ($ucap.Count -eq 1 -and $ucap[0] -ceq "café 日本語") "UTF-8 stdout capture (got: $($ucap -join ';'))"

# 5. hua.exe and hua.cmd start the system's PowerShell, also from a folder with programs of that name
$own = Join-Path $Work "own"
New-Item -ItemType Directory -Force -Path $own | Out-Null
Copy-Item -LiteralPath (Join-Path $env:SystemRoot "System32\hostname.exe") -Destination (Join-Path $own "powershell.exe")
"@echo not the system's" | Set-Content -LiteralPath (Join-Path $own "powershell.cmd") -Encoding ASCII
$noCwd = $env:NoDefaultCurrentDirectoryInExePath
$env:NoDefaultCurrentDirectoryInExePath = $null   # where it is set, no program is looked for in the current folder
$ErrorActionPreference = "Continue"   # what a program writes to stderr is not a failure
Push-Location -LiteralPath $own
try {
    foreach ($l in "hua.exe", "hua.cmd") {
        $got = @(& (Join-Path $Root $l) run $prog -- A 2>$null)
        Check ($got.Count -eq 2 -and $got[1] -ceq "args:A") "$l from a folder with its own powershell (got: $($got -join ';'))"
        Remove-Item -LiteralPath (Join-Path $own "powershell.exe") -ErrorAction SilentlyContinue   # cmd.exe takes the .cmd then
    }
} finally { Pop-Location; $env:NoDefaultCurrentDirectoryInExePath = $noCwd }

Remove-Item -LiteralPath $Work -Recurse -Force -ErrorAction SilentlyContinue
if ($fail -eq 0) { Write-Host "PASS launcher_win ($n checks)" }
exit $fail
