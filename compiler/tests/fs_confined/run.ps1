# Windows twin of run.sh: files.within / files.read_only on the real disk, a folder that is swapped for a junction while calls run,
# and the access lists that write_private and make_private leave. RACE_MS sets how long each race runs. Everything happens below build\fs_confined_win.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$Hua = Join-Path $Root "hua.cmd"
$D = Join-Path $Root "compiler\tests\fs_confined"
$T = Join-Path $Root "build\fs_confined_win"
$Ms = if ($env:RACE_MS) { [int]$env:RACE_MS } else { 5000 }
if (Test-Path -LiteralPath $T) { & cmd /c "rmdir /s /q `"$T`"" }
New-Item -ItemType Directory -Force $T | Out-Null
$fail = 0; $n = 0
function Bad($what) { Write-Output "FAIL fs_confined (Windows): $what"; $script:fail = 1 }
function RunIn($dir, $line) { Push-Location -LiteralPath $dir; $r = @(& cmd /c "$line 2>&1" | ForEach-Object { "$_" }); Pop-Location; return $r }
foreach ($p in @("real", "race_ro", "race_rw", "private")) {
    $o = @(& cmd /c "`"$Hua`" build `"$D\$p.hua`" -OutExe `"$T\$p.exe`" 2>&1" | ForEach-Object { "$_" })
    $n++; if ($LASTEXITCODE -ne 0) { Bad "build $p.hua: $($o -join ' | ')"; exit 1 }
}

New-Item -ItemType Directory -Force "$T\w" | Out-Null
$o = RunIn "$T\w" "`"$T\real.exe`""
$n++; if ($o -cnotcontains "fs_confined ok") { Bad "real.hua: $(($o | Select-Object -First 12) -join ' | ')" }

foreach ($p in @("race_ro", "race_rw")) {
    $w = "$T\$p"
    $real = if ($p -eq "race_rw") { "real" } else { "d" }
    New-Item -ItemType Directory -Force "$w\in\$real", "$w\out" | Out-Null
    if ($p -eq "race_rw") { & cmd /c "mklink /j `"$w\in\d`" `"$w\in\real`" >nul" }
    [IO.File]::WriteAllText("$w\in\$real\f.txt", "IN"); [IO.File]::WriteAllText("$w\out\f.txt", "SECRET"); [IO.File]::WriteAllText("$w\out\secret_name", "s")
    & cmd /c "mklink /j `"$w\in\l`" `"$w\out`" >nul"
    $o = RunIn $w "`"$T\$p.exe`" `"$T\$p.exe`" $Ms"
    Write-Output "$p`: $(@($o)[0])"
    $n++; if ($o -cnotcontains "$p ok") { Bad "${p}: $($o -join ' | ')" }
    $n++; $left = (@(Get-ChildItem -LiteralPath "$w\out" -Force -Recurse | ForEach-Object { $_.Name }) | Sort-Object) -join ","
    if ($left -cne "f.txt,secret_name") { Bad "${p}: out holds $left" }
}

# who may use the files: one entry, this user, and nothing from the folder above
New-Item -ItemType Directory -Force "$T\p" | Out-Null
$me = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
& icacls "$T\p" /grant "*S-1-1-0:(OI)(CI)(R)" | Out-Null   # everybody may read what is made here, unless the file says otherwise
$o = RunIn "$T\p" "`"$T\private.exe`""
$n++; if ($o -cnotcontains "private done") { Bad "private.hua: $($o -join ' | ')" }
function Owners($p) { $a = Get-Acl -LiteralPath $p; $w = $a.GetOwner([Security.Principal.SecurityIdentifier]).Value; $r = @($a.GetAccessRules($true, $true, [Security.Principal.SecurityIdentifier]) | ForEach-Object { "$($_.IdentityReference.Value):$($_.FileSystemRights):$($_.AccessControlType)" }); return "$w / $($r -join ' ')" }
$only = "$me / ${me}:FullControl:Allow"
foreach ($f in @("new.txt", "replaced.txt", "boxed.txt", "made.txt", "dir", "dir\later.txt", "dir\sub", "dir\sub\later.txt")) {
    $n++; $got = Owners "$T\p\$f"
    # What a later ordinary write makes in a private folder has the owner Windows gives any new file: for an elevated
    # administrator (GitHub's runner) that is the Administrators group. Who may use it must still be this user alone.
    if ($f -like "dir\*") { $got = $got -replace "^S-1-5-32-544 /", "$me /" }
    if ($got -cne $only) { Bad "$f may be used by: $got" }
}
$n++; if ((Owners "$T\p\open.txt") -notmatch "S-1-1-0:") { Bad "the test folder does not let everybody read, so the checks above say nothing" }
$n++; $left = @(Get-ChildItem -LiteralPath "$T\p" -Force -Filter "*.tmp").Count; if ($left -ne 0) { Bad "$left temporary file(s) left" }

& cmd /c "rmdir /s /q `"$T`""
if ($fail) { Write-Output "fs_confined (Windows): FAILED"; exit 1 }
Write-Output "fs_confined (Windows): $n checks passed"
exit 0
