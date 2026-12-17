# Windows launcher:  hua.cmd <check|build|test|run> file.hua [-v] [-OutExe out.exe] [-Gui] [-- args for the program]
# Exit codes (all hua commands): 0 ok, 1 failed or refused, 2 usage error, 3 ambiguous / unknown symbol / incomplete result; `run` exits with the program's own code.
# `test` prints failures and one summary line, `-v` (or HUA_VERBOSE=1) adds a PASS line per example; `run` prints only the program's output, `-v` shows the build line on stderr. UNTESTED-WIN
# Written on Linux, not run on Windows yet. Arguments are parsed by hand from $args (no param block), because the
# PowerShell binder rejects a literal "--" as an ambiguous empty parameter.
# Each run uses its own work directory (removed at the end) and the runtime object is compiled once per
# key (hash of the runtime sources plus the compiler flags) in build\rt\<key>, so concurrent runs never share files.
$ErrorActionPreference = "Stop"
$usage = "usage: hua.cmd <check|build|test|run> file.hua [-v] [-OutExe out.exe] [-Gui] [--allow-slow (test --fuzz, patch)] [-- args]   or   hua.cmd pin|trust <plugin folder>   or   hua.cmd toolchain [status|path]"
$all = @($args)
# --allow-slow (any position, before any `--`): fuzz step-limit hits from slow recursion become WARN (HUA_FUZZ_ALLOW_SLOW=1); loops still FAIL
$dd = [array]::IndexOf($all, "--"); $kept = @()
for ($k = 0; $k -lt $all.Count; $k++) { if ([string]$all[$k] -eq "--allow-slow" -and ($dd -lt 0 -or $k -lt $dd)) { $env:HUA_FUZZ_ALLOW_SLOW = "1" } else { $kept += $all[$k] } }
$all = @($kept)
# patch: fuzz faults are WARN unless --strict (HUA_FUZZ_SOFT=1); a loop that never ends always FAILs
if ($all.Count -ge 1 -and [string]$all[0] -eq "patch") { if ($all -contains "--strict") { Remove-Item Env:HUA_FUZZ_SOFT -ErrorAction SilentlyContinue } else { $env:HUA_FUZZ_SOFT = "1" } }
# hua.cmd toolchain: fetch the bundled C compiler (zig cc) once; see tools\toolchain.ps1. UNTESTED-WIN.
if ($all.Count -ge 1 -and [string]$all[0] -eq "toolchain") {
    $rest = if ($all.Count -gt 1) { @($all[1..($all.Count - 1)]) } else { @() }
    & (Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Path) "tools\toolchain.ps1") @rest
    exit $LASTEXITCODE
}
# source tools: hua fmt, outline, impact, context, fm
if ($all.Count -ge 1 -and @("fmt", "outline", "impact", "context", "fm") -contains [string]$all[0]) {
    $HuaTool = Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Path) "bin\hua.exe"
    if (-not (Test-Path -LiteralPath $HuaTool)) { [Console]::Error.WriteLine("Missing $HuaTool. Run .\bootstrap.cmd first."); exit 1 }
    & $HuaTool @all
    exit $LASTEXITCODE
}
if ($all.Count -ge 2 -and [string]$all[0] -eq "patch" -and ($all -contains "--no-test")) {
    $HuaTool = Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Path) "bin\hua.exe"
    if (-not (Test-Path -LiteralPath $HuaTool)) { [Console]::Error.WriteLine("Missing $HuaTool. Run .\bootstrap.cmd first."); exit 1 }
    & $HuaTool @all
    exit $LASTEXITCODE
}
if ($all.Count -lt 2) { [Console]::Error.WriteLine($usage); exit 2 }
$Command = $all[0]
if (@("check", "build", "test", "run", "pin", "trust", "patch") -notcontains $Command) {
    [Console]::Error.WriteLine("hua: unknown command '$Command'"); [Console]::Error.WriteLine($usage); exit 2
}
if ($Command -eq "pin" -or $Command -eq "trust") {   # hua pin <plugin folder>: record the current hash of each file plugin.json lists; hua trust <folder>: allow a native plugin you added (plugins\TRUSTED.json). UNTESTED-WIN
    $HuaPin = Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Path) "bin\hua.exe"
    if (-not (Test-Path -LiteralPath $HuaPin)) { [Console]::Error.WriteLine("Missing $HuaPin. Run .\bootstrap.cmd first."); exit 1 }
    if (-not (Test-Path -LiteralPath $all[1] -PathType Container)) { [Console]::Error.WriteLine("hua: no such plugin folder: $($all[1])"); exit 1 }
    & $HuaPin $Command (Resolve-Path -LiteralPath $all[1]).Path
    exit $LASTEXITCODE
}
$OutExe = ""; $Gui = $false; $Fuzz = $false; $PassArgs = @(); $Verbose = [bool]($env:HUA_VERBOSE -and $env:HUA_VERBOSE -ne "0")
if ($Command -ne "patch") {   # -v / --verbose before the file name (also between --fuzz and it): same as after it
    $k = 1
    while ($k -lt $all.Count -and ([string]$all[$k] -ceq "-v" -or [string]$all[$k] -eq "--verbose" -or ($Command -eq "test" -and [string]$all[$k] -eq "--fuzz"))) {
        if ([string]$all[$k] -eq "--fuzz") { $k++ } else { $Verbose = $true; $all = @($all[0..($k - 1)] + $(if ($k + 1 -lt $all.Count) { $all[($k + 1)..($all.Count - 1)] } else { @() })) }
    }
    if ($all.Count -lt 2) { [Console]::Error.WriteLine($usage); exit 2 }
}
$IsPatchBatch = ($Command -eq "patch") -and ($all -contains "--batch")
if ($Command -eq "test" -and [string]$all[1] -eq "--fuzz") {
    if ($all.Count -lt 3) { [Console]::Error.WriteLine($usage); exit 2 }
    $Fuzz = $true; $EntryHua = $all[2]; $i = 3
} elseif ($IsPatchBatch -and [string]$all[1] -eq "--batch") {
    $EntryHua = ""; $i = 1
} else {
    $EntryHua = $all[1]; $i = 2
}
while ($i -lt $all.Count) {
    $a = [string]$all[$i]
    if ($a -eq "--") { if ($i + 1 -lt $all.Count) { $PassArgs = @($all[($i + 1)..($all.Count - 1)]) }; break }
    elseif ($a -ieq "-OutExe" -or $a -eq "-o") { if ($i + 1 -ge $all.Count) { [Console]::Error.WriteLine("hua: $a needs a file name"); exit 2 }; $OutExe = [string]$all[$i + 1]; $i += 2 }
    elseif ($a -ieq "-Gui") { $Gui = $true; $i++ }
    elseif ($a -ceq "-v" -or $a -eq "--verbose") { $Verbose = $true; $i++ }
    elseif ($a -eq "--fuzz" -and $Command -eq "test") { $Fuzz = $true; $i++ }
    else { $PassArgs = @($all[$i..($all.Count - 1)]); break }   # no "--": everything left goes to the program
}

$RepoRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$HuaExe = Join-Path $RepoRoot "bin\hua.exe"
$RtDir = Join-Path $RepoRoot "compiler\runtime"
if (-not (Test-Path -LiteralPath $HuaExe)) { [Console]::Error.WriteLine("Missing $HuaExe. Run .\bootstrap.cmd first."); exit 1 }
if ($EntryHua -ne "") {
    if (-not (Test-Path -LiteralPath $EntryHua)) { [Console]::Error.WriteLine("hua: no such file: $EntryHua"); exit 1 }
    $EntryAbs = (Resolve-Path -LiteralPath $EntryHua).Path
    $Stem = [System.IO.Path]::GetFileNameWithoutExtension($EntryAbs)
} else {
    $EntryAbs = ""
    $Stem = "batch"
}
if ($Command -eq "patch" -or ($Command -eq "test" -and $Verbose)) { $env:HUA_TEST_VERBOSE = "1" }   # patch output keeps its PASS lines
$Mode = if ($Command -eq "test" -and $Fuzz) { "fuzz" } elseif ($Command -eq "test" -or $Command -eq "check") { "test" } else { "build" }
$Work = Join-Path ([System.IO.Path]::GetTempPath()) ("hua." + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force -Path $Work | Out-Null
$code = 1
$StageHua = Join-Path $Work "$Stem.patched.hua"
$StageManifest = Join-Path $Work "batch.manifest"
$StageInfo = ""
try {
  do {
    $GenC = Join-Path $Work "$Stem.gen.c"
    if ($Command -eq "patch") {
        $pArgs = @("patch")
        for ($pi = 1; $pi -lt $all.Count; $pi++) {
            $pa = [string]$all[$pi]
            if ($pa -eq "--stdin") {
                $bodyPath = Join-Path $Work "body.hua"
                [System.IO.File]::WriteAllText($bodyPath, [Console]::In.ReadToEnd(), (New-Object System.Text.UTF8Encoding($false)))
                $pArgs += @("--body-file", $bodyPath)
            } elseif ($pi -eq 1 -and $EntryAbs -ne "") {
                $pArgs += $EntryAbs
            } else {
                $pArgs += $pa
            }
        }
        $pArgs += @("--stage-c", $GenC, "--stage-hua", $StageHua, "--stage-manifest", $StageManifest)
        $StageInfo = (& $HuaExe @pArgs | Out-String).Trim()
        if ($LASTEXITCODE -ne 0) { if ($StageInfo) { Write-Host $StageInfo }; $code = $LASTEXITCODE; break }
    } else {
        if ($Command -eq "run" -or $Command -eq "test") {   # the "compiled ..." line is build chatter: gone unless -v, then on stderr
            if ($Verbose) { & $HuaExe $Mode $EntryAbs $GenC | ForEach-Object { [Console]::Error.WriteLine($_) } } else { & $HuaExe $Mode $EntryAbs $GenC | Out-Null }
        } else {
            & $HuaExe $Mode $EntryAbs $GenC
        }
        if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE; break }
    }
    if ($Command -eq "check") { Write-Host "OK: $EntryHua checked cleanly"; $code = 0; break }

    $EntryRaw = if ($EntryAbs -ne "") { Get-Content -Raw -Encoding UTF8 -LiteralPath $EntryAbs } else { "" }
    $IsGuiBuild = ($Command -eq "build") -and ($Gui -or ($EntryRaw -match "(?m)^\s*use\s+ui\b"))
    $LinkExtra = if ($IsGuiBuild) { "/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup" } else { "" }

    # C compiler (UNTESTED-WIN for the zig and HUA_CC branches): HUA_CC=msvc forces Visual Studio; HUA_CC=<program> uses that
    # gcc/clang-style compiler; else the bundled zig cc (hua.cmd toolchain); else Visual Studio, as before.
    . (Join-Path $RepoRoot "tools\toolchain.lib.ps1")
    $CcKind = "msvc"; $CcPath = $null; $CcPre = @(); $CcId = "msvc"
    if ($env:HUA_CC -and $env:HUA_CC -ine "msvc") {
        $cc = Get-Command $env:HUA_CC -ErrorAction SilentlyContinue
        if (-not $cc) { [Console]::Error.WriteLine("hua: HUA_CC is set to '$($env:HUA_CC)', which is not a program on this machine"); $code = 1; break }
        $CcKind = "gnu"; $CcPath = $cc.Source; $CcId = "override:$CcPath"
    }
    elseif (-not $env:HUA_CC) {
        $zig = Get-HuaTcZig
        if ($zig) { $p = Get-HuaTcPin; $CcKind = "gnu"; $CcPath = $zig; $CcPre = @("cc"); $CcId = "zig-$($p.Version)-$($p.Sha)" }
    }

    # keyed runtime object: one compile per (runtime sources + flags); dev (`test` / `patch`) uses -O0 / /Od for fast turnaround
    $OptGnu = if ($Command -eq "test" -or $Command -eq "patch") { "-O0" } else { "-O2" }
    $OptMsvc = if ($Command -eq "test" -or $Command -eq "patch") { "/Od" } else { "/O2" }
    $Flags = if ($CcKind -eq "gnu") { "-std=gnu11 $OptGnu -ffp-contract=off -w $CcId" } else { "/nologo /W3 $OptMsvc /std:c11" }
    $sb = New-Object System.Text.StringBuilder
    foreach ($n in "hua_rt.c", "hua_rt.h", "hua_plugin.h", "hua_font_data.h", "stb_truetype.h") {
        [void]$sb.Append([BitConverter]::ToString([Security.Cryptography.SHA256]::Create().ComputeHash([IO.File]::ReadAllBytes((Join-Path $RtDir $n)))).Replace("-", ""))
    }
    [void]$sb.Append($Flags)
    $sha = [System.Security.Cryptography.SHA256]::Create()
    $Key = ([System.BitConverter]::ToString($sha.ComputeHash([System.Text.Encoding]::UTF8.GetBytes($sb.ToString()))) -replace "-", "").Substring(0, 16)
    $RtCache = Join-Path $RepoRoot "build\rt\$Key"
    $RtObj = Join-Path $RtCache $(if ($CcKind -eq "gnu") { "hua_rt.o" } else { "hua_rt.obj" })
    $NeedRt = -not (Test-Path -LiteralPath $RtObj)
    $RtTmp = Join-Path $Work "rt"
    if ($NeedRt) { New-Item -ItemType Directory -Force -Path $RtTmp | Out-Null }

    $OutAbs = $null
    $Built = Join-Path $Work "$Stem.exe"

    # Native plugins (UNTESTED-WIN): the compiler wrote "$GenC.plan" (tab-separated: abi 1; cc <key> <src> <genh> <incs;-joined or -> <defs;-joined or ->; lib <os> <name>).
    # Each cc line is compiled once into build\plug\<key>-<hash of compiler id and flags>\ and linked in; `lib windows` lines add system libraries.
    $PlanObjs = @(); $PlanLibs = @(); $PlanCc = @(); $PlanFail = 0
    $PlanFile = "$GenC.plan"
    if (Test-Path -LiteralPath $PlanFile) {
        $psha = [System.Security.Cryptography.SHA256]::Create()
        $FlagHash = ([System.BitConverter]::ToString($psha.ComputeHash([System.Text.Encoding]::UTF8.GetBytes("$CcId $Flags we-proto"))) -replace "-", "").Substring(0, 16)
        foreach ($line in [System.IO.File]::ReadAllLines($PlanFile)) {
            $f = $line.Split("`t")
            if ($f[0] -eq "abi") { if ($f[1] -ne "1") { [Console]::Error.WriteLine("hua: this plugin plan is for C interface version $($f[1]); hua.ps1 reads version 1"); $PlanFail = 1 } }
            elseif ($f[0] -eq "cc") {
                $ext = if ($CcKind -eq "gnu") { ".o" } else { ".obj" }
                $dir = Join-Path $RepoRoot ("build\plug\" + $f[1] + "-" + $FlagHash)
                $obj = Join-Path $dir ([System.IO.Path]::GetFileNameWithoutExtension($f[2]) + $ext)
                $PlanObjs += $obj
                if (-not (Test-Path -LiteralPath $obj)) { $PlanCc += ,@($f[2], $f[3], $f[4], $f[5], $obj, $dir) }
            }
            elseif ($f[0] -eq "lib" -and $f[1] -eq "windows") { $PlanLibs += $f[2] }
        }
        if ($PlanFail) { $code = 1; break }
    }
    $PlanTmp = Join-Path $Work "plug"

    if ($CcKind -eq "gnu") {
        $GnuFlags = @("-std=gnu11", $OptGnu, "-ffp-contract=off", "-w", "-I", $RtDir)
        $GnuLibs = @("-lshell32", "-luser32", "-lgdi32", "-lwinhttp", "-lws2_32", "-ladvapi32", "-lcomdlg32", "-lole32", "-Wl,--stack,268435456")
        if ($IsGuiBuild) { $GnuLibs += "-mwindows" }
        if ($NeedRt) {
            & $CcPath @CcPre @GnuFlags -c (Join-Path $RtDir "hua_rt.c") -o (Join-Path $RtTmp "hua_rt.o")
            if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE; break }
        }
        $ObjForLink = if ($NeedRt) { Join-Path $RtTmp "hua_rt.o" } else { $RtObj }
        foreach ($pc in $PlanCc) {
            New-Item -ItemType Directory -Force -Path $PlanTmp, $pc[5] | Out-Null
            $a = @($GnuFlags + @("-include", $pc[1]))
            foreach ($d in $pc[2].Split(";")) { if ($d -and $d -ne "-") { $a += @("-I", $d) } }
            foreach ($d in $pc[3].Split(";")) { if ($d -and $d -ne "-") { $a += "-D$d" } }
            $tmpo = Join-Path $PlanTmp ([System.IO.Path]::GetFileName($pc[4]))
            & $CcPath @CcPre @a -c $pc[0] -o $tmpo
            if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE; $PlanFail = 1; break }
            try { Move-Item -LiteralPath $tmpo -Destination $pc[4] -Force -ErrorAction Stop } catch { }
        }
        if ($PlanFail) { break }
        $PlanLibArgs = @($PlanLibs | ForEach-Object { "-l$_" })
        & $CcPath @CcPre @GnuFlags $GenC $ObjForLink @PlanObjs @GnuLibs @PlanLibArgs -o $Built
        if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE; break }
    }
    else {
        # MSVC environment: an already-open developer shell, else cached vcvars64 env in build\msvc_env.txt, else vswhere/vcvars64.bat
        $ClCmd = Get-Command cl.exe -ErrorAction SilentlyContinue
        if (-not $ClCmd) {
            $EnvCache = Join-Path $RepoRoot "build\msvc_env.txt"
            $LoadedCache = $false
            if (Test-Path -LiteralPath $EnvCache) {
                $clines = [System.IO.File]::ReadAllLines($EnvCache)
                if ($clines.Count -ge 2) {
                    $hdr = $clines[0].Split("|")
                    if ($hdr.Count -eq 2 -and (Test-Path -LiteralPath $hdr[0]) -and ([string]([System.IO.File]::GetLastWriteTimeUtc($hdr[0]).Ticks) -eq $hdr[1])) {
                        for ($ei = 1; $ei -lt $clines.Count; $ei++) {
                            $eq = $clines[$ei].IndexOf("=")
                            if ($eq -gt 0) { [System.Environment]::SetEnvironmentVariable($clines[$ei].Substring(0, $eq), $clines[$ei].Substring($eq + 1), "Process") }
                        }
                        $LoadedCache = $true
                    }
                }
            }
            if (-not $LoadedCache) {
                $vcvars = $null
                $vw = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
                if (Test-Path -LiteralPath $vw) {
                    $vs = & $vw -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1
                    if ($vs) { $vcvars = Join-Path $vs "VC\Auxiliary\Build\vcvars64.bat" }
                }
                if (-not $vcvars -or -not (Test-Path -LiteralPath $vcvars)) { $vcvars = "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" }
                if (-not (Test-Path -LiteralPath $vcvars)) { [Console]::Error.WriteLine("hua: no C compiler found. Run 'hua.cmd toolchain' once to fetch the bundled one (about 100 MB, checked against a pinned SHA-256), or install Visual Studio Build Tools, or set HUA_CC."); $code = 1; break }
                $vcOut = cmd /c "`"$vcvars`" >nul && set PATH && set INCLUDE && set LIB && set LIBPATH"
                if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE; break }
                $saveLines = @("$vcvars|$([System.IO.File]::GetLastWriteTimeUtc($vcvars).Ticks)")
                foreach ($vl in $vcOut) {
                    if ($vl -match "^(PATH|INCLUDE|LIB|LIBPATH)=(.*)$") {
                        [System.Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], "Process")
                        $saveLines += "$($Matches[1])=$($Matches[2])"
                    }
                }
                New-Item -ItemType Directory -Force -Path (Join-Path $RepoRoot "build") | Out-Null
                [System.IO.File]::WriteAllLines($EnvCache, $saveLines, (New-Object System.Text.UTF8Encoding($false)))
            }
            $ClCmd = Get-Command cl.exe -ErrorAction SilentlyContinue
            if (-not $ClCmd) { [Console]::Error.WriteLine("hua: cl.exe not found after vcvars64"); $code = 1; break }
        }
        $ClExe = $ClCmd.Source
        $MsvcBase = @("/nologo", "/W3", $OptMsvc, "/std:c11")
        $QuietCl = ($Command -eq "run" -or $Command -eq "test" -or $Command -eq "patch")
        if ($NeedRt) {
            if ($QuietCl) {
                $clOut = & $ClExe @MsvcBase /c "/I$RtDir" "$RtDir\hua_rt.c" "/Fo:$RtTmp\hua_rt.obj"
                if ($LASTEXITCODE -ne 0) { $clOut | ForEach-Object { [Console]::Error.WriteLine($_) }; $code = $LASTEXITCODE; break }
                if ($Verbose) { $clOut | ForEach-Object { [Console]::Error.WriteLine($_) } }
            } else {
                & $ClExe @MsvcBase /c "/I$RtDir" "$RtDir\hua_rt.c" "/Fo:$RtTmp\hua_rt.obj"
                if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE; break }
            }
        }
        $ObjForLink = if ($NeedRt) { "$RtTmp\hua_rt.obj" } else { $RtObj }
        foreach ($pc in $PlanCc) {
            New-Item -ItemType Directory -Force -Path $PlanTmp, $pc[5] | Out-Null
            $ca = @($MsvcBase + @("/we4028", "/we4113", "/we4133", "/we4047", "/c", "/I$RtDir", "/FI$($pc[1])"))
            foreach ($d in $pc[2].Split(";")) { if ($d -and $d -ne "-") { $ca += "/I$d" } }
            foreach ($d in $pc[3].Split(";")) { if ($d -and $d -ne "-") { $ca += "/D$d" } }
            $tmpo = Join-Path $PlanTmp ([System.IO.Path]::GetFileName($pc[4]))
            if ($QuietCl) {
                $clOut = & $ClExe @ca $pc[0] "/Fo:$tmpo"
                if ($LASTEXITCODE -ne 0) { $clOut | ForEach-Object { [Console]::Error.WriteLine($_) }; $code = $LASTEXITCODE; $PlanFail = 1; break }
                if ($Verbose) { $clOut | ForEach-Object { [Console]::Error.WriteLine($_) } }
            } else {
                & $ClExe @ca $pc[0] "/Fo:$tmpo"
                if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE; $PlanFail = 1; break }
            }
            try { Move-Item -LiteralPath $tmpo -Destination $pc[4] -Force -ErrorAction Stop } catch { }
        }
        if ($PlanFail) { break }
        $PlanObjArgs = ""; foreach ($o in $PlanObjs) { $PlanObjArgs += " `"$o`"" }
        foreach ($l in $PlanLibs) { $PlanObjArgs += " $l.lib" }
        New-Item -ItemType Directory -Force -Path $PlanTmp | Out-Null
        $Rsp = Join-Path $PlanTmp "link.rsp"
        [System.IO.File]::WriteAllText($Rsp, "`"$GenC`" `"$ObjForLink`"$PlanObjArgs`r`n", (New-Object System.Text.UTF8Encoding($false)))
        $LinkArgs = @($MsvcBase + @("/I$RtDir", "@$Rsp", "/Fe:$Built", "/Fo:$Work\", "/link", "/STACK:268435456"))
        if ($IsGuiBuild) { $LinkArgs += @("/SUBSYSTEM:WINDOWS", "/ENTRY:mainCRTStartup") }
        if ($QuietCl) {
            $clOut = & $ClExe @LinkArgs
            if ($LASTEXITCODE -ne 0) { $clOut | ForEach-Object { [Console]::Error.WriteLine($_) }; $code = $LASTEXITCODE; break }
            if ($Verbose) { $clOut | ForEach-Object { [Console]::Error.WriteLine($_) } }
        } else {
            & $ClExe @LinkArgs
            if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE; break }
        }
    }
    if ($NeedRt) {
        New-Item -ItemType Directory -Force -Path $RtCache | Out-Null
        try { Move-Item -LiteralPath (Join-Path $RtTmp (Split-Path -Leaf $RtObj)) -Destination $RtObj -ErrorAction Stop } catch { }   # another run may have won
    }

    if ($Command -eq "build") {
        if ($OutExe -eq "") { New-Item -ItemType Directory -Force -Path (Join-Path $RepoRoot "build\cli") | Out-Null; $OutAbs = Join-Path $RepoRoot "build\cli\$Stem.exe" }
        elseif ([System.IO.Path]::IsPathRooted($OutExe)) { $OutAbs = $OutExe }
        else { $OutAbs = Join-Path (Get-Location) $OutExe }
        $tmpOut = "$OutAbs.tmp.$PID"
        Copy-Item -LiteralPath $Built -Destination $tmpOut -Force
        Move-Item -LiteralPath $tmpOut -Destination $OutAbs -Force
        Write-Host "Built: $OutAbs"
        $code = 0; break
    }
    if ($Command -eq "test" -or $Command -eq "patch") {
        $timeoutSec = if ($env:HUA_TEST_TIMEOUT) { [int]$env:HUA_TEST_TIMEOUT } else { 30 }
        $psi = New-Object System.Diagnostics.ProcessStartInfo
        $psi.FileName = $Built
        $psi.UseShellExecute = $false
        $psi.RedirectStandardOutput = $true
        $psi.RedirectStandardError = $true
        $p = [System.Diagnostics.Process]::Start($psi)
        $outTask = $p.StandardOutput.ReadToEndAsync()
        $errTask = $p.StandardError.ReadToEndAsync()
        if (-not $p.WaitForExit($timeoutSec * 1000)) {
            try { $p.Kill() } catch { }
            [Console]::Error.WriteLine("hua: timed out after ${timeoutSec}s")
            $code = 124
        } else {
            $p.WaitForExit()
            $so = $outTask.GetAwaiter().GetResult()
            $se = $errTask.GetAwaiter().GetResult()
            if ($so) { [Console]::Out.Write($so) }
            if ($se) { [Console]::Error.Write($se) }
            $code = $p.ExitCode
        }
    } else {
        & $Built @PassArgs
        $code = $LASTEXITCODE
    }
    if ($Command -eq "patch" -and $code -eq 0 -and (Test-Path -LiteralPath $StageManifest)) {
        $bakDir = Join-Path $Work "backup"
        New-Item -ItemType Directory -Force -Path $bakDir | Out-Null
        $pairs = @()
        $idx = 0
        foreach ($ml in Get-Content -LiteralPath $StageManifest -Encoding UTF8) {
            if (-not $ml.Trim()) { continue }
            $parts = $ml.Split("`t", 2)
            $bak = Join-Path $bakDir ("f_$idx.bak")
            Copy-Item -LiteralPath $parts[1] -Destination $bak -Force
            $pairs += ,@($parts[0], $parts[1], $bak)
            $idx++
        }
        $committed = @()
        $commitErr = $null
        $curTmp = $null
        try {
            foreach ($p in $pairs) {
                $curTmp = "$($p[1]).hua_$([guid]::NewGuid().ToString('N')).tmp"
                $fs = [System.IO.File]::Open($curTmp, [System.IO.FileMode]::CreateNew, [System.IO.FileAccess]::Write)
                try {
                    $bytes = [System.IO.File]::ReadAllBytes($p[0])
                    $fs.Write($bytes, 0, $bytes.Length)
                } finally { $fs.Dispose() }
                Move-Item -LiteralPath $curTmp -Destination $p[1] -Force
                $curTmp = $null
                $committed += ,$p
            }
        } catch {
            $commitErr = $_.Exception.Message
            if ($curTmp) { Remove-Item -LiteralPath $curTmp -Force -ErrorAction SilentlyContinue }
            foreach ($c in $committed) {
                try { Copy-Item -LiteralPath $c[2] -Destination $c[1] -Force } catch { }
            }
        }
        if ($commitErr) {
            [Console]::Error.WriteLine("patch batch commit failed ($commitErr); rolled back all files")
            $code = 1; break
        }
        Write-Host ($StageInfo -replace "^STAGED:", "OK: patched")
    } elseif ($Command -eq "patch" -and $code -eq 0 -and (Test-Path -LiteralPath $StageHua)) {
        $tmpDst = "$EntryAbs.hua_$([guid]::NewGuid().ToString('N')).tmp"
        try {
            $fs = [System.IO.File]::Open($tmpDst, [System.IO.FileMode]::CreateNew, [System.IO.FileAccess]::Write)
            try {
                $bytes = [System.IO.File]::ReadAllBytes($StageHua)
                $fs.Write($bytes, 0, $bytes.Length)
            } finally { $fs.Dispose() }
            Move-Item -LiteralPath $tmpDst -Destination $EntryAbs -Force
            $tmpDst = $null
        } finally {
            if ($tmpDst) { Remove-Item -LiteralPath $tmpDst -Force -ErrorAction SilentlyContinue }
        }
        Write-Host ($StageInfo -replace "^STAGED:", "OK: patched")
    } elseif ($Command -eq "patch" -and $code -ne 0) {
        if ($IsPatchBatch) {
            [Console]::Error.WriteLine("patch tests/fuzz failed; no files changed")
        } else {
            [Console]::Error.WriteLine("patch tests/fuzz failed; $EntryHua untouched")
        }
    }
  } while ($false)
}
finally {
    Remove-Item -LiteralPath $Work -Recurse -Force -ErrorAction SilentlyContinue
}
exit $code
