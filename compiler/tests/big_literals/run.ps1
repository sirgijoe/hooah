# Windows twin of run.sh: written lists and maps of 100,000 items build in minutes at most, and hold what was written.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$T = Join-Path $Root "build\big_literals_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force }
New-Item -ItemType Directory -Force $T | Out-Null
$script:fail = 0; $n = 0
function Write-Bad($m) { Write-Host "FAIL big_literals: $m"; $script:fail = 1 }
$saved = @{}
foreach ($k in "HUA_VERIFY", "HUA_TYPED", "HUA_SPLIT") { $saved[$k] = [Environment]::GetEnvironmentVariable($k); [Environment]::SetEnvironmentVariable($k, $null) }

$nums = New-Object System.Text.StringBuilder; $keys = New-Object System.Text.StringBuilder
for ($i = 0; $i -lt 100000; $i++) {
    $end = " "; if ($i % 10 -eq 9) { $end = "`n" }
    [void]$nums.Append("$i,$end"); [void]$keys.Append("`"k$i`": $i,$end")
}
[IO.File]::WriteAllText("$T\const.hua", "NUMS = [`n" + $nums.ToString() + "]`n`nrule main(sys)`n" + '    sys.print(f"{NUMS.len} {NUMS.sum} {NUMS[77777]}")' + "`nend`n")
[IO.File]::WriteAllText("$T\map.hua", "rule table() {Text: Int}`n    {`n" + $keys.ToString() + "    }`nend`n`nrule main(sys)`n    t = table()`n" + '    sys.print(f"{t.len} {t["k99999"]} {t["k0"]}")' + "`nend`n")
$want = @{ "const" = "100000 4999950000 77777"; "map" = "100000 99999 0" }
foreach ($p in "const", "map") {
    $n++; $out = @(& cmd /c "`"$Root\hua.cmd`" run `"$T\$p.hua`" 2>&1" | ForEach-Object { "$_" }) -join "|"
    if ($out -ne $want[$p]) { if ($out.Length -gt 300) { $out = $out.Substring(0, 300) }; Write-Bad "$p`: got $out, want $($want[$p])" }
}
foreach ($k in $saved.Keys) { [Environment]::SetEnvironmentVariable($k, $saved[$k]) }
if ($script:fail -eq 0) { Write-Host "big_literals (Windows): ok ($n checks)" }
exit $script:fail
