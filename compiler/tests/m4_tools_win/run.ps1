# M4 verification: native hua.exe launcher (35 hostile args + BatBadBut + capture),
# --version, hua new keywords/Win devices, patch --stdin extra decl, fmt data-field keywords, lsp bad Content-Length
$ErrorActionPreference = "Continue"
$Repo = (Resolve-Path "$PSScriptRoot\..\..\..").Path
$HuaExe = Join-Path $Repo "hua.exe"
$Tmp = Join-Path $env:TEMP "hua-m4-tools-test"
if (Test-Path $Tmp) { Remove-Item $Tmp -Recurse -Force }
New-Item -ItemType Directory -Force $Tmp | Out-Null

$Fail = 0
function Check([string]$Name, [bool]$Cond, [string]$Detail = "") {
    if ($Cond) { Write-Host "  ok: $Name" }
    else { Write-Host "  FAIL: $Name ($Detail)"; $script:Fail++ }
}

# 1. --version & startup speed
# Best of 5: the first start of a freshly built exe can be slow (virus scan), the fast path itself is what is measured.
$best = [int]::MaxValue
foreach ($n in 1..5) {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    $v1 = (& $HuaExe --version 2>&1) -join ""
    $sw.Stop()
    $best = [Math]::Min($best, [int]$sw.ElapsedMilliseconds)
}
Check "hua.exe --version prints hua 3.0" ($LASTEXITCODE -eq 0 -and $v1 -eq "hua 3.0") "$v1 (rc=$LASTEXITCODE)"
Check "hua.exe --version fast path (< 200ms)" ($best -lt 200) "$best ms"

# 2. BatBadBut: 'nofile&ver.hua' must NOT run ver
$bb = (& $HuaExe check 'nofile&ver.hua' 2>&1) -join "`n"
$bbRc = $LASTEXITCODE
Check "hua.exe check 'nofile&ver.hua' does not execute ver" ($bbRc -ne 0 -and $bb -notmatch "Microsoft Windows") "rc=$bbRc out=$bb"

# 3. 35 hostile arguments + stdout capture + file redirection
$echoApp = Join-Path $Tmp "echo_args.hua"
Set-Content -Path $echoApp -Value @"
rule main(sys)
    sys.print(f"N={sys.args.len}")
    each i from 0..sys.args.len
        sys.print(f"{i}:{sys.args[i]}")
    end
end
"@ -Encoding UTF8

# Use Python subprocess (exact CreateProcessW argv) so PowerShell 5.1's caller-side quoting bug doesn't corrupt the test input
$py = Get-Command python, python3, py -CommandType Application -ErrorAction SilentlyContinue |
    Where-Object { & $_.Source -c "import sys; sys.exit(sys.version_info[0] != 3)" 2>$null; $LASTEXITCODE -eq 0 } |
    Select-Object -First 1 -ExpandProperty Source
if (-not $py) { Write-Host "FAIL m4_tools_win: Python 3 not found on PATH"; exit 1 }
$pyScript = Join-Path $Tmp "check35.py"
Set-Content -Path $pyScript -Value @'
import subprocess, sys
hostile = [
    'a&b', 'a|b', 'a^b', '%PATH%', 'a>b', 'a<b', 'a;b', 'a,b', 'a=b',
    'hello world', 'two  spaces', '"quoted"', 'back\\slash', 'end\\', 'a\\"b',
    '', ' ', '!', '$HOME', '`tick`', '(parens)', '[brackets]', '{braces}',
    'a&ver', 'foo|echo PWN', '--allow-slow', '--strict', '-v', '-o', '--',
    'C:\\temp\\a b\\', 'line1', '100%', 'a&&b||c', 'unicode-é-日本語'
]
p = subprocess.run([sys.argv[1], 'run', sys.argv[2], '--'] + hostile, capture_output=True, text=True, encoding='utf-8')
lines = p.stdout.splitlines()
if p.returncode != 0 or len(lines) != len(hostile) + 1 or lines[0] != f'N={len(hostile)}':
    print(f'FAIL rc={p.returncode} len={len(lines)} stderr={p.stderr}')
    sys.exit(1)
for i, h in enumerate(hostile):
    if lines[i + 1] != f'{i}:{h}':
        print(f'MISMATCH {i}: expected {h!r} got {lines[i+1]!r}')
        sys.exit(1)
print('OK35')
'@ -Encoding UTF8
$pyCheck = & $py $pyScript $HuaExe $echoApp
Check "hua.exe run forwards 35 hostile args intact (CreateProcessW)" ($LASTEXITCODE -eq 0 -and ($pyCheck -join "") -match "OK35") ($pyCheck -join "`n")

$psCap = (& $HuaExe run $echoApp -- "ps-capture-ok") -join "`n"
Check "PowerShell variable capture from hua.exe run works" ($LASTEXITCODE -eq 0 -and $psCap -match "0:ps-capture-ok") $psCap

$redirFile = Join-Path $Tmp "redir.txt"
& $HuaExe run $echoApp -- "redir-ok" > $redirFile
$redirTxt = Get-Content $redirFile -Raw
Check "hua.exe run > out.txt writes captured stdout" ($redirTxt -match "0:redir-ok") $redirTxt

# 4. hua new rejects keywords & Windows device names
foreach ($badName in @("rule", "if", "end", "when", "CON", "NUL", "com1", "lpt9")) {
    $nout = (& $HuaExe new $badName $Tmp 2>&1) -join "`n"
    Check "hua new rejects $badName" ($LASTEXITCODE -ne 0 -and $nout -match "refused") $nout
}

# 5. patch --stdin adding a second rule without --add is refused
$patchFile = Join-Path $Tmp "p.hua"
Set-Content -Path $patchFile -Value ">> foo(1) == 2`nrule foo(x Int) Int`n    x + 1`nend`n" -Encoding UTF8
$twoRules = "rule foo(x Int) Int`n    x + 2`nend`n`nrule extra(x Int) Int`n    x`nend`n"
$pout = ($twoRules | & $HuaExe patch $patchFile foo --stdin --no-test 2>&1) -join "`n"
$pRc = $LASTEXITCODE
$pAfter = Get-Content $patchFile -Raw
Check "patch --stdin adding 2nd rule without --add refused" ($pRc -ne 0 -and $pout -match "found 2 declarations" -and $pAfter -notmatch "extra") "rc=$pRc out=$pout"

# 6. hua fmt handles data fields named data, when, each, if, while
$fmtFile = Join-Path $Tmp "fmt_kw.hua"
[System.IO.File]::WriteAllText($fmtFile, "data KwFields`n    data Text`n    when Int`n    each Bool`n    if Text`n    while Int`nend`n`nrule main(sys)`n    k = KwFields(`"a`", 1, true, `"b`", 2)`n    sys.print(k.data)`nend`n", [System.Text.UTF8Encoding]::new($false))
$fout = (& $HuaExe fmt $fmtFile --check 2>&1) -join "`n"
Check "hua fmt --check passes on data fields named data/when/each/if/while" ($LASTEXITCODE -eq 0) $fout

# 7. hua lsp rejects negative and 20-digit Content-Length with JSON-RPC -32600
function Test-LspBad([string]$Header) {
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $HuaExe
    $psi.Arguments = "lsp"
    $psi.UseShellExecute = $false
    $psi.RedirectStandardInput = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $p = [System.Diagnostics.Process]::Start($psi)
    $p.StandardInput.Write($Header)
    $p.StandardInput.Close()
    $out = $p.StandardOutput.ReadToEnd()
    $p.WaitForExit(60000) | Out-Null
    return $out
}
$lspNeg = Test-LspBad "Content-Length: -5`r`n`r`n"
Check "hua lsp negative Content-Length returns JSON-RPC -32600" ($lspNeg -match '"code":-32600') $lspNeg
$lspBig = Test-LspBad "Content-Length: 99999999999999999999`r`n`r`n"
Check "hua lsp 20-digit Content-Length returns JSON-RPC -32600" ($lspBig -match '"code":-32600') $lspBig

Remove-Item $Tmp -Recurse -Force -ErrorAction SilentlyContinue
if ($Fail -gt 0) {
    Write-Host "FAIL m4_tools_win ($Fail failure(s))"
    exit 1
}
Write-Host "PASS m4_tools_win (17 checks)"
