# UNTESTED-WIN: written on Linux, not run on Windows. Dot-sourced by tools\toolchain.ps1 and hua.ps1.
# Same meaning as tools/toolchain.lib.sh: where the bundled C compiler lives and what is pinned.
# The folder is %HUA_TOOLCHAIN_DIR%, else %LOCALAPPDATA%\hua\toolchain, never inside the repository.
$script:HuaToolsDir = $PSScriptRoot
function Get-HuaTcPinFile { if ($env:HUA_TOOLCHAIN_PIN) { return $env:HUA_TOOLCHAIN_PIN } else { return (Join-Path $script:HuaToolsDir "toolchain.pin") } }
function Get-HuaTcPlatform {
    $a = [System.Runtime.InteropServices.RuntimeInformation]::OSArchitecture.ToString()
    if ($a -eq "Arm64") { return "windows-aarch64" } else { return "windows-x86_64" }
}
function Get-HuaTcPin {   # returns @{ Version; Sha; Size; Url } for this platform ($null fields when not pinned)
    $r = @{ Version = $null; Sha = $null; Size = $null; Url = $null }
    $plat = Get-HuaTcPlatform
    foreach ($line in Get-Content -LiteralPath (Get-HuaTcPinFile)) {
        $f = ($line.Trim() -split "\s+")
        if ($f.Count -ge 2 -and $f[0] -eq "version") { $r.Version = $f[1] }
        elseif ($f.Count -ge 4 -and $f[0] -eq $plat) { $r.Sha = $f[1]; $r.Size = $f[2]; $r.Url = $f[3] }
    }
    return $r
}
function Get-HuaTcDir {
    if ($env:HUA_TOOLCHAIN_DIR) { return $env:HUA_TOOLCHAIN_DIR }
    return (Join-Path $env:LOCALAPPDATA "hua\toolchain")
}
# Path of the installed bundled zig.exe, or $null. Installed means the folder carries the marker that
# toolchain.ps1 writes for exactly the pinned hash of this platform.
function Get-HuaTcZig {
    $p = Get-HuaTcPin
    if (-not $p.Sha -or -not $p.Version) { return $null }
    $d = Join-Path (Get-HuaTcDir) ("zig-" + $p.Version + "-" + (Get-HuaTcPlatform))
    $m = Join-Path $d ".pinned-sha256"; $z = Join-Path $d "ziglang\zig.exe"
    try {
        if ((Test-Path -LiteralPath $m) -and (Test-Path -LiteralPath $z) -and ((Get-Content -Raw -LiteralPath $m).Trim() -eq $p.Sha)) { return $z }
    } catch { return $null }
    return $null
}
