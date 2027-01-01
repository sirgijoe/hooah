# MCP parity & refusal suite (Windows): verifies initialize, tools/list (14 tools), all 14 tool calls,
# workspace confinement (outside, .., absolute, junction), self-patch guard, unknown tool, and malformed JSON.
$ErrorActionPreference = "Continue"
$root = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)))
$hua = Join-Path $root "bin\hua.exe"
$golden = Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot "golden.json") | ConvertFrom-Json
$T = Join-Path ([System.IO.Path]::GetTempPath()) ("mcp_parity." + [guid]::NewGuid().ToString("N"))
$outDir = Join-Path ([System.IO.Path]::GetTempPath()) ("mcp_out." + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force -Path $T, $outDir | Out-Null

function Cleanup {
    Remove-Item -Recurse -Force -LiteralPath $T, $outDir -ErrorAction SilentlyContinue
}
function Fail-Suite([string]$msg) {
    Write-Output "FAIL mcp_parity: $msg"
    Cleanup
    exit 1
}

try {
    [System.IO.File]::WriteAllText((Join-Path $T "app.hua"), @"
rule add1(x Int) Int
    x + 1
end

>> add1(2) == 3
rule main(sys)
    sys.print(Text(add1(2)))
end
"@, (New-Object System.Text.UTF8Encoding($false)))

    # Create a directory junction inside $T pointing outside ($outDir)
    [System.IO.File]::WriteAllText((Join-Path $outDir "ext.hua"), "rule ext() Int`n    1`nend`n", (New-Object System.Text.UTF8Encoding($false)))
    $junc = Join-Path $T "escape_link"
    cmd /c mklink /J "`"$junc`"" "`"$outDir`"" | Out-Null

    $reqs = @(
        '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-03-26"}}',
        '{"jsonrpc":"2.0","id":2,"method":"tools/list"}',
        '{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"hua_outline","arguments":{"file":"app.hua"}}}',
        '{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"hua_context","arguments":{"file":"app.hua","name":"add1"}}}',
        '{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"hua_impact","arguments":{"entry":"app.hua","name":"add1"}}}',
        '{"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"hua_fm","arguments":{"for":"json"}}}',
        '{"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"hua_deps","arguments":{"file":"app.hua"}}}',
        '{"jsonrpc":"2.0","id":8,"method":"tools/call","params":{"name":"hua_slice","arguments":{"file":"app.hua","rules":["add1"]}}}',
        '{"jsonrpc":"2.0","id":9,"method":"tools/call","params":{"name":"hua_search","arguments":{"word":"add1"}}}',
        '{"jsonrpc":"2.0","id":10,"method":"tools/call","params":{"name":"hua_check","arguments":{"file":"app.hua"}}}',
        '{"jsonrpc":"2.0","id":11,"method":"tools/call","params":{"name":"hua_test","arguments":{"file":"app.hua"}}}',
        '{"jsonrpc":"2.0","id":12,"method":"tools/call","params":{"name":"hua_diagnose","arguments":{"file":"app.hua"}}}',
        '{"jsonrpc":"2.0","id":13,"method":"tools/call","params":{"name":"hua_status","arguments":{}}}',
        '{"jsonrpc":"2.0","id":14,"method":"tools/call","params":{"name":"hua_new","arguments":{"name":"sub"}}}',
        '{"jsonrpc":"2.0","id":15,"method":"tools/call","params":{"name":"hua_rename","arguments":{"file":"app.hua","old":"add1","new":"inc1"}}}',
        '{"jsonrpc":"2.0","id":16,"method":"tools/call","params":{"name":"hua_patch","arguments":{"file":"app.hua","name":"inc1","body":"rule inc1(x Int) Int\n    x + 2\nend\n\n>> inc1(2) == 4","no_test":true}}}',
        '{"jsonrpc":"2.0","id":17,"method":"tools/call","params":{"name":"hua_outline","arguments":{"file":"../outside.hua"}}}',
        '{"jsonrpc":"2.0","id":18,"method":"tools/call","params":{"name":"hua_rename","arguments":{"file":"../../etc/x.hua","old":"a","new":"b"}}}',
        '{"jsonrpc":"2.0","id":19,"method":"tools/call","params":{"name":"hua_outline","arguments":{"file":"C:\\Windows\\win.ini"}}}',
        '{"jsonrpc":"2.0","id":20,"method":"tools/call","params":{"name":"no_such_tool","arguments":{}}}',
        '{"jsonrpc":"2.0","id":21,"method":"tools/call","params":{"name":"hua_outline","arguments":{"file":"escape_link\\ext.hua"}}}',
        '{"jsonrpc":"2.0","id":22,"method":"tools/call","params":{"name":"hua_patch","arguments":{"file":"escape_link\\newsub\\new.hua","name":"f","add":true,"body":"rule f() Int\n    1\nend","no_test":true}}}',
        '{bad json'
    )
    # Capture plain CLI outputs before hua_rename/hua_patch mutate app.hua
    $appP = Join-Path $T "app.hua"
    $huaPs1 = Join-Path $root "hua.ps1"
    $cliWant = @(
        ((& $hua outline $appP 2>&1 | Out-String).Trim() -replace "\r\n", "`n"),
        ((& $hua context $appP add1 2>&1 | Out-String).Trim() -replace "\r\n", "`n"),
        ((& $hua impact $appP add1 2>&1 | Out-String).Trim() -replace "\r\n", "`n"),
        ((& $hua fm --for json 2>&1 | Out-String).Trim() -replace "\r\n", "`n"),
        ((& $hua deps $appP 2>&1 | Out-String).Trim() -replace "\r\n", "`n"),
        ((& $hua slice $appP add1 2>&1 | Out-String).Trim() -replace "\r\n", "`n"),
        ((& $hua search add1 $T 2>&1 | Out-String).Trim() -replace "\r\n", "`n"),
        ((& powershell -NoProfile -ExecutionPolicy Bypass -File $huaPs1 check $appP 2>&1 | Out-String).Trim() -replace "\r\n", "`n")
    )

    $inFile = Join-Path $T "in.jsonl"
    [System.IO.File]::WriteAllText($inFile, ($reqs -join "`n") + "`n", (New-Object System.Text.UTF8Encoding($false)))
    $rawOut = cmd /c "`"$hua`" mcp --root `"$T`" < `"$inFile`" 2>&1"
    if ($LASTEXITCODE -ne 0) { Fail-Suite "hua mcp exited $LASTEXITCODE" }
    $lines = @($rawOut | Where-Object { $_.Trim() -ne "" })
    if ($lines.Count -ne $reqs.Count) { Fail-Suite "expected $($reqs.Count) replies, got $($lines.Count)" }

    $r0 = $lines[0] | ConvertFrom-Json
    if ($r0.result.protocolVersion -ne $golden.protocolVersion) { Fail-Suite "protocolVersion mismatch: $($r0.result.protocolVersion)" }
    $r1 = $lines[1] | ConvertFrom-Json
    $tnames = @($r1.result.tools | ForEach-Object { $_.name })
    if (($tnames -join ",") -ne ($golden.tools -join ",")) { Fail-Suite "tools list mismatch" }

    for ($i = 0; $i -lt $golden.isError.Count; $i++) {
        $obj = $lines[$i + 2] | ConvertFrom-Json
        if ([bool]$obj.result.isError -ne [bool]$golden.isError[$i]) {
            Fail-Suite "req $($i + 3) isError=$($obj.result.isError), want $($golden.isError[$i]): $($obj.result.content[0].text)"
        }
    }
    for ($i = 0; $i -lt $cliWant.Count; $i++) {
        $obj = $lines[$i + 2] | ConvertFrom-Json
        $gotTxt = ($obj.result.content[0].text.Trim() -replace "\r\n", "`n")
        if ($gotTxt -ne $cliWant[$i]) {
            Fail-Suite "req $($i + 3) text mismatch against plain CLI"
        }
    }
    $rJunc = $lines[20] | ConvertFrom-Json
    if (-not $rJunc.result.isError -or $rJunc.result.content[0].text -notmatch "outside workspace root") {
        Fail-Suite "junction escape was not refused: $($rJunc.result.content[0].text)"
    }
    $rJuncNew = $lines[21] | ConvertFrom-Json
    if (-not $rJuncNew.result.isError -or $rJuncNew.result.content[0].text -notmatch "outside workspace root") {
        Fail-Suite "junction non-existent nested write was not refused: $($rJuncNew.result.content[0].text)"
    }
    # B121: with `no_test` the patch ran twice, so an `add` wrote the rule and then answered "already exists" (one rule, and a batch)
    $N = Join-Path $T "no_test_proj"; New-Item -ItemType Directory -Force $N | Out-Null
    [System.IO.File]::WriteAllText((Join-Path $N "app.hua"), "rule one() Int`n    1`nend`n`n>> one() == 1`n", (New-Object System.Text.UTF8Encoding($false)))
    $add = '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"hua_patch","arguments":{"file":"app.hua","name":"two","body":"rule two() Int\n    2\nend","add":true,"no_test":true}}}'
    $batch = '{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"hua_patch","arguments":{"file":"app.hua","edits":[{"name":"three","body":"rule three() Int\n    3\nend","add":true}],"no_test":true}}}'
    $ntIn = Join-Path $T "nt.jsonl"
    [System.IO.File]::WriteAllText($ntIn, (@($add, $batch, $add) -join "`n") + "`n", (New-Object System.Text.UTF8Encoding($false)))
    $nt = @(cmd /c "`"$hua`" mcp --root `"$N`" < `"$ntIn`" 2>&1" | ForEach-Object { $_ | ConvertFrom-Json })
    if ($nt[0].result.isError -or $nt[1].result.isError -or -not $nt[2].result.isError -or $nt[2].result.content[0].text -notmatch "already exists") {
        Fail-Suite "hua_patch add with no_test: $(($nt | ForEach-Object { $_.result.content[0].text }) -join ' / ')"
    }

    $rBad = $lines[22] | ConvertFrom-Json
    if ($rBad.error.code -ne $golden.bad_json_error_code) { Fail-Suite "bad json code $($rBad.error.code)" }

    # Self-patch guard when --root is repo root
    $selfReq = '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"hua_patch","arguments":{"file":"compiler/src/ast.hua","name":"ProgramAst","body":"data ProgramAst\nend","no_test":true}}}'
    $selfIn = Join-Path $T "self.jsonl"
    [System.IO.File]::WriteAllText($selfIn, $selfReq + "`n", (New-Object System.Text.UTF8Encoding($false)))
    $selfOut = (cmd /c "`"$hua`" mcp --root `"$root`" < `"$selfIn`" 2>&1") | ConvertFrom-Json
    if (-not $selfOut.result.isError -or $selfOut.result.content[0].text -notmatch "compiler/plugin sources") {
        Fail-Suite "self-patch guard failed: $($selfOut.result.content[0].text)"
    }

    # Live stale-cache checks in a single long-lived `hua mcp` process:
    # same-size external edit, added file, deleted file, and renamed rule
    $C = Join-Path $T "cache_proj"
    New-Item -ItemType Directory -Force -Path $C | Out-Null
    $cApp = Join-Path $C "app.hua"
    [System.IO.File]::WriteAllText($cApp, "rule cmp1(x Int) Bool`n    x > 1`nend`n`n>> cmp1(2)`nrule main(sys)`n    sys.print(Text(cmp1(2)))`nend`n", (New-Object System.Text.UTF8Encoding($false)))
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $hua
    $psi.Arguments = "mcp --root `"$C`""
    $psi.RedirectStandardInput = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $false
    $psi.UseShellExecute = $false
    $psi.StandardOutputEncoding = [System.Text.Encoding]::UTF8
    $origInEnc = [Console]::InputEncoding
    [Console]::InputEncoding = New-Object System.Text.UTF8Encoding($false)
    $proc = [System.Diagnostics.Process]::Start($psi)
    [Console]::InputEncoding = $origInEnc
    function Send-Mcp([string]$j) {
        $proc.StandardInput.WriteLine($j)
        $proc.StandardInput.Flush()
        $rl = $proc.StandardOutput.ReadLine()
        if (-not $rl) { throw "EOF from hua mcp on: $j" }
        $obj = $rl | ConvertFrom-Json
        if (-not $obj.result) { throw "non-result reply on [$j]: $rl" }
        return $obj
    }
    $c1 = Send-Mcp '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"hua_context","arguments":{"file":"app.hua","name":"cmp1"}}}'
    $c2 = Send-Mcp '{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"hua_context","arguments":{"file":"app.hua","name":"cmp1"}}}'
    # The FM core comes with the first context reply of a session only; `core: true` asks for it again.
    $t1 = $c1.result.content[0].text; $t2 = $c2.result.content[0].text
    if ($t1 -notmatch "x > 1" -or $t2 -notmatch "x > 1") { Fail-Suite "cache warm mismatch" }
    if (-not $t1.Contains("## FM Core") -or $t2.Contains("## FM Core")) { Fail-Suite "the FM core must come with the first context reply only" }
    $c2b = Send-Mcp '{"jsonrpc":"2.0","id":40,"method":"tools/call","params":{"name":"hua_context","arguments":{"file":"app.hua","name":"cmp1","core":true}}}'
    if ($c2b.result.content[0].text -ne $t1) { Fail-Suite "core: true must include the FM core again" }
    # Same-size external edit (> -> <)
    [System.IO.File]::WriteAllText($cApp, "rule cmp1(x Int) Bool`n    x < 1`nend`n`n>> cmp1(2)`nrule main(sys)`n    sys.print(Text(cmp1(2)))`nend`n", (New-Object System.Text.UTF8Encoding($false)))
    $c3 = Send-Mcp '{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"hua_context","arguments":{"file":"app.hua","name":"cmp1"}}}'
    if ($c3.result.content[0].text -notmatch "x < 1") { Fail-Suite "stale cache after same-size edit" }
    # Added file outside server
    $cExtra = Join-Path $C "extra.hua"
    [System.IO.File]::WriteAllText($cExtra, "rule needle_fn() Int`n    7`nend`n", (New-Object System.Text.UTF8Encoding($false)))
    $c4 = Send-Mcp '{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"hua_search","arguments":{"word":"needle_fn"}}}'
    if ($c4.result.isError -or $c4.result.content[0].text -notmatch "extra.hua") { Fail-Suite "stale cache after added file" }
    # Deleted file outside server
    Remove-Item -Force -LiteralPath $cExtra
    $c5 = Send-Mcp '{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"hua_search","arguments":{"word":"needle_fn"}}}'
    if (-not $c5.result.isError) { Fail-Suite "stale cache after deleted file" }
    # Renamed rule
    $c6 = Send-Mcp '{"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"hua_rename","arguments":{"file":"app.hua","old":"cmp1","new":"cmp2"}}}'
    $c7 = Send-Mcp '{"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"hua_outline","arguments":{"file":"app.hua"}}}'
    if ($c6.result.isError -or $c7.result.content[0].text -notmatch "cmp2") { Fail-Suite "stale cache after rename" }
    # Imported-module edit must invalidate hua_deps
    $cMod = Join-Path $C "mod_u.hua"
    [System.IO.File]::WriteAllText($cMod, "rule u1() Int`n    1`nend`n", (New-Object System.Text.UTF8Encoding($false)))
    [System.IO.File]::WriteAllText($cApp, "use mod_u`n`nrule cmp2(x Int) Int`n    mod_u.u1() + x`nend`n", (New-Object System.Text.UTF8Encoding($false)))
    $c8 = Send-Mcp '{"jsonrpc":"2.0","id":8,"method":"tools/call","params":{"name":"hua_deps","arguments":{"file":"app.hua"}}}'
    if ($c8.result.isError -or $c8.result.content[0].text -notmatch "mod_u \(3 lines\)") { Fail-Suite "hua_deps initial failed: $($c8.result.content[0].text)" }
    [System.IO.File]::WriteAllText($cMod, "rule u1() Int`n    1`nend`n`nrule u2() Int`n    2`nend`n", (New-Object System.Text.UTF8Encoding($false)))
    $c9 = Send-Mcp '{"jsonrpc":"2.0","id":9,"method":"tools/call","params":{"name":"hua_deps","arguments":{"file":"app.hua"}}}'
    if ($c9.result.isError -or $c9.result.content[0].text -notmatch "mod_u \(7 lines\)") { Fail-Suite "stale cache in hua_deps after imported module edit: $($c9.result.content[0].text)" }
    # Error/fallback recovery in long-lived server
    $cBad = Join-Path $C "bad_syntax.hua"
    [System.IO.File]::WriteAllText($cBad, "rule broken(`n", (New-Object System.Text.UTF8Encoding($false)))
    $c10 = Send-Mcp '{"jsonrpc":"2.0","id":10,"method":"tools/call","params":{"name":"hua_check","arguments":{"file":"bad_syntax.hua"}}}'
    if (-not $c10.result.isError) { Fail-Suite "expected isError on bad_syntax.hua" }
    Remove-Item -Force -LiteralPath $cBad
    $c11 = Send-Mcp '{"jsonrpc":"2.0","id":11,"method":"tools/call","params":{"name":"hua_outline","arguments":{"file":"app.hua"}}}'
    if ($c11.result.isError -or $c11.result.content[0].text -notmatch "cmp2") { Fail-Suite "server failed to recover after error/fallback" }
    # Mutation-safety: repeated check -> outline -> check on a file with 1 warning must stay 1 warning
    $cWarn = Join-Path $C "warn_mod.hua"
    [System.IO.File]::WriteAllText($cWarn, "rule wfn() Int`n    unused_x = 1`n    42`nend`n", (New-Object System.Text.UTF8Encoding($false)))
    $w1 = Send-Mcp '{"jsonrpc":"2.0","id":12,"method":"tools/call","params":{"name":"hua_check","arguments":{"file":"warn_mod.hua"}}}'
    $w2 = Send-Mcp '{"jsonrpc":"2.0","id":13,"method":"tools/call","params":{"name":"hua_outline","arguments":{"file":"warn_mod.hua"}}}'
    $w3 = Send-Mcp '{"jsonrpc":"2.0","id":14,"method":"tools/call","params":{"name":"hua_check","arguments":{"file":"warn_mod.hua"}}}'
    if ($w1.result.content[0].text -notmatch "with 1 warning" -or $w2.result.content[0].text -notmatch "wfn" -or $w3.result.content[0].text -notmatch "with 1 warning") {
        Fail-Suite "AstCache mutation check failed: [$($w1.result.content[0].text)] / [$($w3.result.content[0].text)]"
    }
    # Edit-loop: edit imported mod_u.hua and re-run outline --project on app.hua
    [System.IO.File]::WriteAllText($cMod, "rule u1() Int`n    1`nend`n`nrule u3() Int`n    3`nend`n", (New-Object System.Text.UTF8Encoding($false)))
    $o1 = Send-Mcp '{"jsonrpc":"2.0","id":15,"method":"tools/call","params":{"name":"hua_outline","arguments":{"file":"app.hua","project":true}}}'
    if ($o1.result.isError -or $o1.result.content[0].text -notmatch "u3") { Fail-Suite "stale AstCache on outline --project after imported module edit" }
    # Widened read-only consistency: outline, deps, slice, impact, context --project in mixed order twice + check
    $ro1a = (Send-Mcp '{"jsonrpc":"2.0","id":16,"method":"tools/call","params":{"name":"hua_outline","arguments":{"file":"app.hua"}}}').result.content[0].text
    $ro1b = (Send-Mcp '{"jsonrpc":"2.0","id":17,"method":"tools/call","params":{"name":"hua_deps","arguments":{"file":"app.hua"}}}').result.content[0].text
    $ro1c = (Send-Mcp '{"jsonrpc":"2.0","id":18,"method":"tools/call","params":{"name":"hua_slice","arguments":{"file":"app.hua","rules":["cmp2"]}}}').result.content[0].text
    $ro1d = (Send-Mcp '{"jsonrpc":"2.0","id":19,"method":"tools/call","params":{"name":"hua_impact","arguments":{"entry":"app.hua","name":"u1"}}}').result.content[0].text
    $ro1e = (Send-Mcp '{"jsonrpc":"2.0","id":20,"method":"tools/call","params":{"name":"hua_context","arguments":{"file":"app.hua","project":true}}}').result.content[0].text
    $roChk = Send-Mcp '{"jsonrpc":"2.0","id":21,"method":"tools/call","params":{"name":"hua_check","arguments":{"file":"app.hua"}}}'
    $ro2e = (Send-Mcp '{"jsonrpc":"2.0","id":22,"method":"tools/call","params":{"name":"hua_context","arguments":{"file":"app.hua","project":true}}}').result.content[0].text
    $ro2d = (Send-Mcp '{"jsonrpc":"2.0","id":23,"method":"tools/call","params":{"name":"hua_impact","arguments":{"entry":"app.hua","name":"u1"}}}').result.content[0].text
    $ro2c = (Send-Mcp '{"jsonrpc":"2.0","id":24,"method":"tools/call","params":{"name":"hua_slice","arguments":{"file":"app.hua","rules":["cmp2"]}}}').result.content[0].text
    $ro2b = (Send-Mcp '{"jsonrpc":"2.0","id":25,"method":"tools/call","params":{"name":"hua_deps","arguments":{"file":"app.hua"}}}').result.content[0].text
    $ro2a = (Send-Mcp '{"jsonrpc":"2.0","id":26,"method":"tools/call","params":{"name":"hua_outline","arguments":{"file":"app.hua"}}}').result.content[0].text
    if ($roChk.result.isError -or $ro1a -ne $ro2a -or $ro1b -ne $ro2b -or $ro1c -ne $ro2c -or $ro1d -ne $ro2d -or $ro1e -ne $ro2e) {
        Fail-Suite "read-only AstCache consistency mismatch across mixed tool order"
    }
    $proc.StandardInput.Close()
    $proc.WaitForExit(60000) | Out-Null
    # Fresh server restart recovers cleanly with empty cache
    $restartIn = Join-Path $T "restart.jsonl"
    [System.IO.File]::WriteAllText($restartIn, '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"hua_outline","arguments":{"file":"app.hua"}}}' + "`n", (New-Object System.Text.UTF8Encoding($false)))
    $restartOut = (cmd /c "`"$hua`" mcp --root `"$C`" < `"$restartIn`" 2>&1") | ConvertFrom-Json
    if ($restartOut.result.isError -or $restartOut.result.content[0].text -notmatch "cmp2") {
        Fail-Suite "fresh restarted hua mcp failed: $($restartOut.result.content[0].text)"
    }

    Write-Output "PASS mcp_parity"
    Cleanup
}
catch {
    Fail-Suite $_.Exception.Message
}
