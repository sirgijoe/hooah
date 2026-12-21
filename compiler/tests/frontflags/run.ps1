# Front-end flags (Dec 20 2026): the Python front end is not in the repository, so hua.cmd rejects its flags and commands the same way hua.sh does
# (exit 2 and an `unknown flag` / `unknown command` line on stderr) instead of sending them to WSL. tools/test_hua_sh.sh has the hua.sh version.
# The fixture is written to a temporary folder here (no fixture files, so no MANIFEST rows).
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$Hua = Join-Path $Root "hua.cmd"
$fail = 0
function Bad($m) { Write-Host "FAIL frontflags (Windows): $m"; $script:fail = 1 }
$T = Join-Path ([System.IO.Path]::GetTempPath()) ("frontflags." + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force -Path $T | Out-Null
$utf8 = New-Object System.Text.UTF8Encoding $false
[System.IO.File]::WriteAllText((Join-Path $T "ff.hua"), "rule g() Int`n    2`nend`n`n>> g() == 2`n", $utf8)
function Run([string]$argline) {
    $of = Join-Path $T "o.txt"; $ef = Join-Path $T "e.txt"
    Push-Location -LiteralPath $T
    & cmd /c "`"$Hua`" $argline >`"$of`" 2>`"$ef`""
    $script:rc = $LASTEXITCODE
    Pop-Location
    $script:o = (@(Get-Content -LiteralPath $of | ForEach-Object { "$_" }) -join " | ")
    $script:e = (@(Get-Content -LiteralPath $ef | ForEach-Object { "$_" }) -join " | ")
}
function Rejects([string]$argline, [string]$want) {
    Run $argline
    if ($rc -ne 2) { Bad "$argline should exit 2 (rc $rc): $e" }
    elseif (-not $e.Contains($want)) { Bad "$argline should say $want : $e" }
}
try {
    Rejects "check ff.hua --json" "unknown flag ``--json``"
    Rejects "test ff.hua --coverage" "unknown flag ``--coverage``"
    Rejects "test ff.hua --json" "unknown flag ``--json``"
    Rejects "lint ff.hua" "unknown command ``lint``"
    Run "test ff.hua"
    if ($rc -ne 0) { Bad "plain test should still pass (rc $rc): $e" }
    Run "check ff.hua --timings"
    if ($rc -ne 0 -or $o -notmatch 'codegen 0 ms') { Bad "check --timings should report codegen 0 ms (rc $rc): $o" }
    # A6: launcher vs hua.exe parity for version, unknown command, and spelling hints
    Run "version"
    if ($rc -ne 0 -or $o -notmatch '^hua ') { Bad "version should exit 0 and print 'hua ...' (rc $rc): o='$o' e='$e'" }
    Rejects "chek" "did you mean"
    Rejects "no_such_command" "unknown command"
    # A3: hua test <folder> with subfolders must test the folder's own files and not abort on the subfolder note
    $dir = Join-Path $T "dir_sub"
    $sub = Join-Path $dir "sub"
    New-Item -ItemType Directory -Force -Path $sub | Out-Null
    [System.IO.File]::WriteAllText((Join-Path $dir "ok.hua"), "rule f() Int`n    2`nend`n`n>> f() == 2`n", $utf8)
    [System.IO.File]::WriteAllText((Join-Path $sub "child.hua"), "rule c() Int`n    3`nend`n`n>> c() == 3`n", $utf8)
    Run "test dir_sub"
    if ($rc -ne 0 -or $o -notmatch 'subfolders? with examples' -or $o -notmatch '1 files pass') { Bad "test folder with subfolders failed (rc $rc): o='$o' e='$e'" }
    $ps1 = [System.IO.File]::ReadAllText((Join-Path $Root "hua.ps1"))
    if ($ps1 -match '(?i)astra|python') { Bad "hua.ps1 still routes to the Python front end" }
    $fm = [System.IO.File]::ReadAllText((Join-Path $Root "docs\FM.md"))
    if ($fm.Contains("Python front end")) { Bad "docs\FM.md still names the Python front end" }
} finally {
    Remove-Item -LiteralPath $T -Recurse -Force -ErrorAction SilentlyContinue
}
if ($fail -eq 0) { Write-Host "PASS frontflags (Windows)" } else { exit 1 }
