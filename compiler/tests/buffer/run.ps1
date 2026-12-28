# D9 (Dec 2026): Windows twin of run.sh for `Buffer` (the sanitizer runs are only in run.sh), run as `cmd /c "hua.cmd ... 2>&1"`.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$Hua = Join-Path $Root "hua.cmd"
$D = Join-Path $Root "compiler\tests\buffer"
$T = Join-Path $Root "build\buffer_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force }
New-Item -ItemType Directory -Force "$T\p" | Out-Null
$fail = 0; $n = 0
$utf8 = New-Object System.Text.UTF8Encoding($false)
function Put($f, [string]$s) { [System.IO.File]::WriteAllText($f, $s.Replace("`r`n", "`n"), $utf8) }
function Hua([string]$line) { $script:out = @(& cmd /c "`"$Hua`" $line 2>&1" | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE; $script:all = $script:out -join "`n" }
function Ok($good, $what) { $script:n++; if (-not $good) { Write-Host "FAIL buffer (Windows): ${what}: exit $($script:rc): $((($script:out) | Select-Object -First 6) -join ' | ')"; $script:fail = 1 } }

Hua "run `"$D\values.hua`""; Ok ($rc -eq 0 -and $out[-1] -ceq "8748 181 1000") "run values.hua"
foreach ($v in "HUA_TYPED=0", "HUA_SPLIT=0", "HUA_VERIFY=1") {
    $k, $x = $v.Split("="); [Environment]::SetEnvironmentVariable($k, $x)
    Hua "test `"$D\values.hua`""; Ok ($rc -eq 0 -and $all.Contains("15 examples: 15 passed, 0 failed")) "values.hua with $v"
    [Environment]::SetEnvironmentVariable($k, $null)
}

# every fault, in the typed and in the untyped build
foreach ($ty in "1", "0") {
    $env:HUA_TYPED = $ty
    Hua "build `"$D\faults.hua`" -o `"$T\faults$ty.exe`""; Ok (Test-Path -LiteralPath "$T\faults$ty.exe") "build faults.hua (typed $ty)"
    $env:HUA_TYPED = $null
    foreach ($line in [System.IO.File]::ReadAllLines("$D\faults.expected")) {
        $c, $want = $line.Split("`t")
        $script:out = @(& cmd /c "`"$T\faults$ty.exe`" $c 2>&1 <nul" | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE
        Ok ($rc -ne 0 -and ($out -join "`n").Contains($want)) "fault $c (typed $ty)"
    }
}

# a 3840x2160 RGBA picture: the peak of the process may not pass that of a 1x1 picture by more than the picture and 3% (the start of the process has a peak of its own, so a little less is right too)
Hua "build `"$D\invert.hua`" -o `"$T\invert.exe`""; Ok (Test-Path -LiteralPath "$T\invert.exe") "build invert.hua"
function Peak([string]$size, [string]$want) {
    $si = New-Object System.Diagnostics.ProcessStartInfo "$T\invert.exe", $size
    $si.UseShellExecute = $false; $si.RedirectStandardOutput = $true
    $p = [System.Diagnostics.Process]::Start($si)
    $line = $p.StandardOutput.ReadLine(); $p.Refresh(); $kb = [int]($p.PeakWorkingSet64 / 1024)
    try { $p.Kill() } catch {}
    $script:out = @($line); $script:rc = 0
    Ok ($line -ceq $want) "invert $size"
    $kb
}
$small = Peak "1 1" "4 255 1020 255 255 255"
$big = Peak "3840 2160" "33177600 4199178240 6376181760 255 255 255"
$more = $big - $small
$script:out = @("$big KiB against $small KiB for a 1x1 picture"); Ok ($more -ge 30000 -and $more -le 33372) "peak memory of a 32400 KiB picture"
Write-Host "note buffer: a 32400 KiB picture inverted in place takes $more KiB more than a 1x1 picture"

Copy-Item "$D\values.hua", "$D\kit.hua" "$T\p"; Put "$T\p\hua.toml" ""
$A = "$T\p\values.hua"
Hua "outline `"$A`""; Ok ($all.Contains("rule use_key(key Buffer) Bytes")) "outline shows the type"
Hua "impact `"$A`" invert"; Ok ($all.Contains("IMPACT invert: 3 sites")) "impact of a rule that takes a Buffer"
Hua "rename `"$T\p\kit.hua`" Picture.pixels rgba"; Ok ([System.IO.File]::ReadAllText("$T\p\kit.hua").Contains("    p.rgba[at + 3] = 255")) "rename a field that holds a Buffer"
Hua "test `"$A`""; Ok ($all.Contains("15 examples: 15 passed, 0 failed")) "after the rename"
Copy-Item "$D\values.hua" "$T\p\f.hua"; $f0 = [System.IO.File]::ReadAllText("$T\p\f.hua")
Hua "fmt `"$T\p\f.hua`""; Ok ([System.IO.File]::ReadAllText("$T\p\f.hua") -ceq $f0) "fmt leaves values.hua as it is"
Hua "check `"$D\unused.hua`""; Ok ($all.Contains("line 4: warning: ``buf.int16_le(..)`` computes a value") -and $all.Contains("line 5: warning: ``Buffer(..)`` builds a value") -and -not $all.Contains("line 6") -and -not $all.Contains("line 7")) "reads and Buffers on their own line"
Hua "fm --topic pixels"; Ok ($all.Contains("makes ``n`` zero bytes")) "fm --topic pixels"

if ($fail -eq 0) { Write-Host "PASS buffer ($n checks)" }
exit $fail
