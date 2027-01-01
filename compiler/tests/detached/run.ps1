# Windows twin of run.sh: programs that outlive ours (start_detached's token, adopt). Ends only the programs it started, by the id in their token.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$Hua = Join-Path $Root "hua.cmd"
$D = Join-Path $Root "compiler\tests\detached"
$T = Join-Path $Root "build\detached_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force -ErrorAction SilentlyContinue }
New-Item -ItemType Directory -Force $T | Out-Null
$fail = 0; $n = 0; $lines = @()
function Bad($m) { Write-Output "FAIL detached (Windows): $m"; $script:fail = 1 }
function Test-Line($want, $what) { $script:n++; if ($script:lines -cnotcontains $want) { Bad "${what}: lacks [$want]: $(($script:lines | Select-Object -First 14) -join ' | ')" } }
function Test-True($ok, $what) { $script:n++; if (-not $ok) { Bad $what } }
function Find-Ours { @(Get-Process -Name "detached_t" -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $X }) }
$X = "$T\detached_t.exe"
foreach ($typed in "1", "0") {
    $env:HUA_TYPED = $typed
    $lines = @(& cmd /c "`"$Hua`" build `"$D\detached.hua`" -OutExe `"$X`" 2>&1" | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0) { Bad "build detached.hua: $($lines -join ' | ')"; exit 1 }

    # one program starts it and ends, another takes it over
    $token = "$(& $X give $X 60000)".Trim()
    $id = [int]($token -split ":")[1]
    Test-True ($token -cmatch '^[A-Za-z0-9:-]{1,80}$') "the token [$token]"
    # ending the program that adopted it leaves it running: by itself, and from outside
    $lines = @(& $X hold $token end | ForEach-Object { "$_" })
    Test-Line 'holding running' "adopt from another program"
    $holder = Start-Process -FilePath $X -ArgumentList "hold", $token -PassThru -WindowStyle Hidden
    Start-Sleep -Milliseconds 700
    $holder.Kill(); $holder.WaitForExit()
    Test-True ($null -ne (Get-Process -Id $id -ErrorAction SilentlyContinue)) "it ended with a program that had adopted it"
    $lines = @(& $X take $token | ForEach-Object { "$_" })
    Test-Line 'running [] true proc: an adopted program has no pipes' "an adopted id"
    Test-Line 'closed: failed:no such process' "close"
    Test-Line 'after kill: killed, killed, wait true, adopt absent' "kill"
    Test-True ($null -eq (Get-Process -Id $id -ErrorAction SilentlyContinue)) "kill left it running"

    # what it started ends with it
    $token = "$(& $X tree $X "$T\deep.txt")".Trim()
    Start-Sleep -Milliseconds 3000
    Test-True ((Find-Ours).Count -eq 2) "the tree is not two programs: $((Find-Ours).Count)"
    $lines = @(& $X take $token | ForEach-Object { "$_" })
    Test-Line 'after kill: killed, killed, wait true, adopt absent' "kill of a tree"
    # Windows ends the rest of a tree a moment after the kill returns; a slow machine needs longer than a check at once
    for ($i = 0; $i -lt 150 -and (Find-Ours).Count -gt 0; $i++) { Start-Sleep -Milliseconds 100 }
    Test-True ((Find-Ours).Count -eq 0) "what it started is still there"

    $lines = @(& $X watch $X | ForEach-Object { "$_" })
    Test-Line 'wait: true, in time true, ended, ended' "wait"
    Test-Line 'kill after the end: ended, adopt absent' "after the end"
    Test-Line 'quick: token true, adopt absent' "a program that is over at once"

    $lines = @(& $X wrong $X | ForEach-Object { "$_" })
    Test-Line 'token true, adopt hold' "a token"
    Test-Line 'another start: absent' "the same id, another start"
    Test-Line '64 at once: 64, one closed: true' "64 ids"
    Test-Line 'after kill: absent' "after kill"
    Test-True (@($lines -cmatch '^\[').Count -eq 0) "a text that is no token: $(@($lines -cmatch '^\[') -join ' | ')"

    $lines = @(& cmd /c "`"$Hua`" run `"$D\too_many.hua`" 2>&1" | ForEach-Object { "$_" })
    Test-Line 'fault[R809]: proc: more than 64 adopted programs' "the 65th"
    foreach ($p in Find-Ours) { Bad "left behind: $($p.Id)"; $p.Kill() }
}
Remove-Item Env:HUA_TYPED
if ($fail -eq 0) { Write-Output "PASS detached (Windows, $n checks)" }
exit $fail
