# M3 pinning bypasses + Windows locked file + proc NUL verification
$ErrorActionPreference = "Continue"
$Repo = (Resolve-Path "$PSScriptRoot\..\..\..").Path
$Hua = Join-Path $Repo "hua.ps1"
$HuaBin = Join-Path $Repo "bin\hua.exe"
$Tmp = Join-Path $env:TEMP "hua-m3-pin-test"
if (Test-Path $Tmp) { Remove-Item $Tmp -Recurse -Force }
New-Item -ItemType Directory -Force $Tmp | Out-Null

$Fail = 0
function Check([string]$Name, [bool]$Cond, [string]$Detail = "") {
    if ($Cond) { Write-Host "  ok: $Name" }
    else { Write-Host "  FAIL: $Name ($Detail)"; $script:Fail++ }
}

function Invoke-HuaCheck([string]$File, [string]$PluginRoot = "") {
    $oldRoot = $env:HUA_PLUGIN_ROOT
    if ($PluginRoot -ne "") { $env:HUA_PLUGIN_ROOT = $PluginRoot }
    try {
        $out = (& powershell -NoProfile -ExecutionPolicy Bypass -File $Hua check $File 2>&1) -join "`n"
        $rc = $LASTEXITCODE
    } finally {
        if ($null -eq $oldRoot) { Remove-Item Env:\HUA_PLUGIN_ROOT -ErrorAction SilentlyContinue }
        else { $env:HUA_PLUGIN_ROOT = $oldRoot }
    }
    return @{ Code = $rc; Out = $out }
}

# Temp plugin root for trust tests (never modifies repo's plugins/trusted-local.json)
$FakeRoot = Join-Path $Tmp "shipped"
New-Item -ItemType Directory -Force $FakeRoot | Out-Null
Set-Content -Path "$FakeRoot\CHECKED.json" -Value '{"format":1,"plugins":{}}' -Encoding UTF8

# Helper to create a minimal native plugin in a temp project and trust it in $FakeRoot
function New-TestProj([string]$Dir) {
    New-Item -ItemType Directory -Force "$Dir\plugins\np\src" | Out-Null
    New-Item -ItemType Directory -Force "$Dir\plugins\np\inc" | Out-Null
    Set-Content -Path "$Dir\plugins\np\np.hua" -Value "rule val() Int`n    native `"np_val`"()`nend`n" -Encoding UTF8
    Set-Content -Path "$Dir\plugins\np\FM-np.md" -Value "# np`n" -Encoding UTF8
    Set-Content -Path "$Dir\plugins\np\src\np.c" -Value "#include `"hua_plugin.h`"`n#include `"np.gen.h`"`nint64_t np_val(void) { return 5; }`n" -Encoding UTF8
    Set-Content -Path "$Dir\plugins\np\src\AUDIT.txt" -Value "audit ok`n" -Encoding UTF8
    Set-Content -Path "$Dir\plugins\np\plugin.json" -Value '{"format":1,"name":"np","version":"0.1.0","kind":"native","hua":"3.0","needs":[],"requires":[],"modules":["np"],"fm":"FM-np.md","fake":"","native":{"abi":1,"sources":["src/np.c"],"include":["inc"],"defines":[],"system_libs":{},"upstream":{"name":"np","version":"0.1.0","source":"test","sha256":"0"},"audit":"src/AUDIT.txt"},"files":{}}' -Encoding UTF8
    & $HuaBin pin "$Dir\plugins\np" | Out-Null
    $oldR = $env:HUA_PLUGIN_ROOT
    $env:HUA_PLUGIN_ROOT = $FakeRoot
    & $HuaBin trust "$Dir\plugins\np" | Out-Null
    if ($null -eq $oldR) { Remove-Item Env:\HUA_PLUGIN_ROOT -ErrorAction SilentlyContinue } else { $env:HUA_PLUGIN_ROOT = $oldR }
    Set-Content -Path "$Dir\app.hua" -Value "use np`nrule main(sys)`n    sys.print(np.val())`nend`n" -Encoding UTF8
}

# 1. Unpinned header beside C source file MUST be refused
$p1 = Join-Path $Tmp "p1"
New-TestProj $p1
Set-Content -Path "$p1\plugins\np\src\sneaky.h" -Value "#define X 1005`n" -Encoding UTF8
$r1 = Invoke-HuaCheck "$p1\app.hua" $FakeRoot
Check "unpinned header beside C source refused" ($r1.Code -ne 0 -and $r1.Out -match "not listed in files") $r1.Out

# 2. #include with .. escaping plugin folder MUST be refused
$p2 = Join-Path $Tmp "p2"
New-TestProj $p2
Set-Content -Path "$p2\plugins\np\src\np.c" -Value "#include `"../../../outside.h`"`nint64_t np_val(void) { return 5; }`n" -Encoding UTF8
& $HuaBin pin "$p2\plugins\np" | Out-Null
$oldR = $env:HUA_PLUGIN_ROOT; $env:HUA_PLUGIN_ROOT = $FakeRoot; & $HuaBin trust "$p2\plugins\np" | Out-Null; if ($null -eq $oldR) { Remove-Item Env:\HUA_PLUGIN_ROOT -ErrorAction SilentlyContinue } else { $env:HUA_PLUGIN_ROOT = $oldR }
$r2 = Invoke-HuaCheck "$p2\app.hua" $FakeRoot
Check "#include .. escaping plugin refused" ($r2.Code -ne 0 -and $r2.Out -match "disallowed #include") $r2.Out

# 3. Header 17 folders deep MUST be refused
$p3 = Join-Path $Tmp "p3"
New-TestProj $p3
$deep = "$p3\plugins\np\inc"
1..18 | ForEach-Object { $deep = Join-Path $deep "d$_" }
New-Item -ItemType Directory -Force $deep | Out-Null
Set-Content -Path "$deep\h.h" -Value "/* deep */" -Encoding UTF8
$r3 = Invoke-HuaCheck "$p3\app.hua" $FakeRoot
Check "header >16 folders deep refused" ($r3.Code -ne 0 -and $r3.Out -match "maximum nesting depth") $r3.Out

# 4. Recursive `hua pin` pins nested headers inside inc/sub/h.h
$p4 = Join-Path $Tmp "p4"
New-TestProj $p4
New-Item -ItemType Directory -Force "$p4\plugins\np\inc\sub" | Out-Null
Set-Content -Path "$p4\plugins\np\inc\sub\h.h" -Value "#define SUB_OK 1`n" -Encoding UTF8
& $HuaBin pin "$p4\plugins\np" | Out-Null
$pj4 = Get-Content "$p4\plugins\np\plugin.json" -Raw
Check "recursive hua pin records inc/sub/h.h" ($pj4 -match "inc/sub/h.h") $pj4

# 5. Project plugin shadowing shipped plugin's dependency MUST be refused
$p5 = Join-Path $Tmp "p5"
New-Item -ItemType Directory -Force "$p5\plugins\url" | Out-Null
Set-Content -Path "$p5\plugins\url\url.hua" -Value "rule fake() Int`n    1`nend`n" -Encoding UTF8
Set-Content -Path "$p5\plugins\url\FM-url.md" -Value "# fake url`n" -Encoding UTF8
Set-Content -Path "$p5\plugins\url\plugin.json" -Value '{"format":1,"name":"url","version":"0.1.0","kind":"hua","hua":"3.0","needs":[],"requires":[],"modules":["url"],"fm":"FM-url.md","fake":"","files":{}}' -Encoding UTF8
& $HuaBin pin "$p5\plugins\url" | Out-Null
Set-Content -Path "$p5\app.hua" -Value "use httpd`nrule main(sys)`n    sys.print(httpd.default_limits().max_conns)`nend`n" -Encoding UTF8
$r5 = Invoke-HuaCheck "$p5\app.hua"
Check "project plugin shadowing shipped dependency refused" ($r5.Code -ne 0 -and $r5.Out -match "exists in this project and in Hooah") $r5.Out

# 6. Windows locked file returns fs.Failed, NOT fs.NotFound
$lockFile = Join-Path $Tmp "locked.txt"
Set-Content -Path $lockFile -Value "secret" -Encoding UTF8
$lockApp = Join-Path $Tmp "lock_test.hua"
$lockEsc = $lockFile.Replace("\", "\\")
Set-Content -Path $lockApp -Value @"
use fs
rule main(sys)
    when sys.files.read("$lockEsc")
        Pass(s) => sys.print("PASS:" + s)
        Fail(e) =>
            when e
                fs.NotFound(_) => sys.print("NOTFOUND")
                fs.Denied(_) => sys.print("DENIED")
                fs.Failed(_, why) => sys.print("FAILED:" + why)
                _ => sys.print("OTHER")
            end
    end
end
"@ -Encoding UTF8
$lockExe = Join-Path $Tmp "lock_test.exe"
& $Hua build $lockApp -OutExe $lockExe | Out-Null
$fs = [System.IO.File]::Open($lockFile, [System.IO.FileMode]::Open, [System.IO.FileAccess]::ReadWrite, [System.IO.FileShare]::None)
try {
    $lockOut = (& $lockExe 2>&1) -join "`n"
} finally {
    $fs.Close()
}
Check "Windows locked file returns fs.Failed (not NotFound)" ($lockOut -match "^FAILED:") $lockOut

# 7. proc.Result.stdout preserves bytes after NUL as U+FFFD (not truncated)
$nulApp = Join-Path $Tmp "nul_test.hua"
Set-Content -Path $nulApp -Value @"
rule main(sys)
    when sys.proc.run_args("powershell", ["-NoProfile", "-Command", "[Console]::OpenStandardOutput().Write([byte[]]@(97,0,98), 0, 3)"], 5000)
        Pass(r) => sys.print(f"len={r.stdout.len} bytes={r.stdout_bytes.len} eq={r.stdout == `"a\u{FFFD}b`"}")
        Fail(e) => sys.print("FAIL:" + e)
    end
end
"@ -Encoding UTF8
$nulOut = (& $Hua run $nulApp 2>&1) -join "`n"
Check "proc.Result.stdout replaces NUL with U+FFFD (no truncation)" ($nulOut -match "len=3 bytes=3 eq=true") $nulOut

Remove-Item $Tmp -Recurse -Force -ErrorAction SilentlyContinue
if ($Fail -gt 0) {
    Write-Host "FAIL m3_pinning_win ($Fail failure(s))"
    exit 1
}
Write-Host "PASS m3_pinning_win (7 checks)"
