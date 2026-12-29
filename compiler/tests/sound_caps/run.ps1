# sys.audio, sys.mic, sys.midi (module sound), Windows twin of run.sh.
$ErrorActionPreference = "Continue"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
Set-Location -LiteralPath $Root
$D = Join-Path $Root "compiler\tests\sound_caps"
$T = Join-Path $Root "build\sound_caps_win"
if (Test-Path -LiteralPath $T) { Remove-Item -LiteralPath $T -Recurse -Force }
New-Item -ItemType Directory -Force "$T\plugins", "$T\try\native" | Out-Null
$script:fail = 0; $script:n = 0
function Ok($good, $what) { $script:n++; if (-not $good) { Write-Host "FAIL sound_caps (Windows): ${what}: $($script:out -join ' | ')"; $script:fail = 1 } }
function Run([string]$line) { $script:out = @(& cmd /c "$line 2>&1" | ForEach-Object { "$_" }); $script:rc = $LASTEXITCODE }
$oldRoot = $env:HUA_PLUGIN_ROOT
try {
    $env:HUA_PLUGIN_ROOT = Join-Path $D "shipped"
    Run "`"$Root\hua.cmd`" build `"$D\entry.hua`" -o `"$T\entry.exe`""; Ok ($rc -eq 0) "entry.hua builds"
    Run "`"$T\entry.exe`""; Ok ($rc -eq 0 -and "$out" -eq "[11, 22, 34]") "the real ones"
    Run "`"$T\entry.exe`" fake"; Ok ($rc -ne 0 -and "$out".Contains("fault[R821]") -and "$out".Contains("needs the real sound output; use its fake")) "a fake for a native rule that cannot fail"
    $env:HUA_PLUGIN_ROOT = Join-Path $T "plugins"
    Run "`"$Root\hua.cmd`" trust `"$D\plugins\snddemo`""
    foreach ($w in 'play sound (`audio` in its needs)', 'use the microphone (`mic` in its needs)', 'use the MIDI ports (`midi` in its needs)') { Ok ("$out".Contains("asks to $w")) "hua trust says: $w" }
} finally { $env:HUA_PLUGIN_ROOT = $oldRoot }
function Audit($part, $needs, $want, $src) {
    if ($src) { [IO.File]::WriteAllText("$T\try\native\try.c", $src) } else { Copy-Item "$D\try.c" "$T\try\native\try.c" }
    [IO.File]::WriteAllText("$T\try\plugin.json", "{ `"needs`": [$needs], `"native`": {`"abi`":2,`"sources`":[`"native/try.c`"],`"include`":[],`"defines`":[`"$part`"],`"audit`":`"native/AUDIT.txt`"} }")
    Run "powershell -NoProfile -ExecutionPolicy Bypass -File tools\plugin_audit.ps1 `"$T\try`""
    if ($want -eq "ok") { Ok ($rc -eq 0) "the audit refuses $part with needs $needs" }
    else { Ok ($rc -eq 1 -and ($out -join "").Contains("but its C code calls:") -and ($out -join "").Contains($want)) "the audit lets $part pass with needs $needs (status $rc)" }
}
Audit "PLAY" '"audio"' "ok"; Audit "RECORD" '"mic"' "ok"; Audit "MIDI" '"midi"' "ok"
Audit "PLAY" '"mic", "midi"' "waveOutGetNumDevs"; Audit "RECORD" '"audio", "midi"' "waveInGetNumDevs"; Audit "MIDI" '"audio", "mic"' "midiInGetNumDevs"
# the direction given to a call that does both
$com = "__declspec(dllimport) long __stdcall CoCreateInstance(void*, void*, unsigned, void*, void**);`nenum { eRender, eCapture };`nint hp_try_go(void* c) { return CoCreateInstance(c, c, eCapture, c, &c); }`n"
Audit "X" '"mic", "audio"' "ok" $com; Audit "X" '"audio"' "eCapture(mic)" $com
if ($fail -eq 0) { Write-Host "PASS sound_caps (Windows) ($n checks)" }
exit $fail
