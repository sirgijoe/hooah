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

    Write-Output "PASS mcp_parity"
    Cleanup
}
catch {
    Fail-Suite $_.Exception.Message
}
