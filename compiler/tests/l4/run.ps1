# Windows twin of run.sh: fixes for known bugs (Dec 2026).
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$Hua = Join-Path $Root "hua.cmd"
$D = Join-Path $Root "compiler\tests\l4"
$T = Join-Path $Root "build\l4_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force }
New-Item -ItemType Directory -Force "$T\zf" | Out-Null
$fail = 0; $n = 0
function Ok($good, $what) { $script:n++; if (-not $good) { Write-Host "FAIL l4 (Windows): ${what}: exit $($script:rc): $((($script:out) | Select-Object -First 6) -join ' | ')"; $script:fail = 1 } }
function Build($name) { $script:out = @(& cmd /c "`"$Hua`" build `"$D\$name.hua`" -OutExe `"$T\$name.exe`" 2>&1" | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE; Ok ($rc -eq 0) "build $name.hua" }
function RunIn($dir, $line) { Push-Location -LiteralPath $dir; $script:out = @(& cmd /c "$line 2>&1" | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE; Pop-Location; $script:all = $script:out -join "`n" }

# files.zip takes regular files only
Build "zip_folder"
RunIn "$T\zf" "`"$T\zip_folder.exe`""
Ok ($rc -eq 0 -and $all.Contains("failed d: it is a folder, not a file") -and $all.Contains("left a zip: false")) "zip of a folder"
RunIn "$T\zf" "`"$T\zip_folder.exe`" NUL"
Ok ($all.Contains("failed NUL:")) "zip of a device"

# files.zip says why it refuses a name
$out = @(& cmd /c "`"$Hua`" test `"$D\zip_names.hua`" 2>&1" | ForEach-Object { "$_" }); $rc = $LASTEXITCODE
Ok ($rc -eq 0) "zip_names.hua examples"

# httpd: a partly received request must not make step stop waiting
$env:HUA_PLUGIN_ROOT = Join-Path $Root "plugins"
$out = @(& cmd /c "`"$Hua`" run `"$Root\plugins\httpd\tests\idle.hua`" 2>&1" | ForEach-Object { "$_" }); $rc = $LASTEXITCODE; $all = $out -join "`n"
Remove-Item Env:\HUA_PLUGIN_ROOT
Ok ($rc -eq 0 -and $all.Contains("idle turns waited: true") -and $all.Contains("request completed: 1")) "a partly received request"

# build -Gui makes a windows program (PE subsystem 2, no console window) with the bundled compiler and with Visual Studio
function Subsystem($exe) { if (-not (Test-Path -LiteralPath $exe)) { return 0 }; $b = [IO.File]::ReadAllBytes($exe); $pe = [BitConverter]::ToInt32($b, 0x3C); return [BitConverter]::ToUInt16($b, $pe + 92) }
[IO.File]::WriteAllText("$T\g.hua", "rule main(sys)`n    sys.print(`"gui ok`")`nend`n")
$vw = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
$kinds = @(""); if (Test-Path -LiteralPath $vw) { $kinds += "msvc" }
$saved = $env:HUA_CC
foreach ($k in $kinds) {
    $env:HUA_CC = $k; $tag = if ($k) { $k } else { "default" }
    foreach ($g in @("-Gui", "")) {
        $exe = "$T\g_$tag$g.exe"
        $out = @(& cmd /c "`"$Hua`" build `"$T\g.hua`" -OutExe `"$exe`" $g 2>&1" | ForEach-Object { "$_" }); $rc = $LASTEXITCODE
        $want = if ($g) { 2 } else { 3 }
        $got = Subsystem $exe
        Ok ($rc -eq 0 -and $got -eq $want) "build $g ($tag compiler): subsystem $got, want $want"
        $said = @(& cmd /c "`"$exe`" 2>&1" | ForEach-Object { "$_" }) -join "`n"
        Ok ($said.Contains("gui ok")) "the program built with $g ($tag compiler) runs: $said"
    }
}
$env:HUA_CC = $saved

if ($fail -eq 0) { Write-Host "l4 (Windows): ok ($n checks)" }
exit $fail
