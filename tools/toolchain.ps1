# UNTESTED-WIN: written on Linux, not run on Windows. Same behaviour as tools/toolchain.sh.
# hua.cmd toolchain [status|path]: fetch the bundled C compiler (zig cc), check it against the pinned SHA-256, install it.
#   (no argument)  fetch and verify if missing; print where it is
#   status         installed (exit 0) or not (exit 1); never downloads
#   path           print the path of zig.exe (exit 1 if not installed)
$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot "toolchain.lib.ps1")
$sub = if ($args.Count -ge 1) { [string]$args[0] } else { "install" }
$pin = Get-HuaTcPin; $plat = Get-HuaTcPlatform
if (-not $pin.Version) { [Console]::Error.WriteLine("toolchain: the pin file has no version"); exit 1 }
$have = Get-HuaTcZig
if ($sub -eq "status") { if ($have) { Write-Host "installed: $have (zig $($pin.Version), $plat)"; exit 0 }; Write-Host "not installed (zig $($pin.Version), $plat); run: hua.cmd toolchain"; exit 1 }
if ($sub -eq "path") { if ($have) { Write-Host $have; exit 0 }; exit 1 }
if ($sub -ne "install") { [Console]::Error.WriteLine("usage: hua.cmd toolchain [status|path]"); exit 2 }
if (-not $pin.Sha -or -not $pin.Url) { [Console]::Error.WriteLine("toolchain: no pinned compiler for $plat. Install Visual Studio Build Tools or set HUA_CC."); exit 1 }
if ($have) { Write-Host "toolchain: already installed: $have"; exit 0 }
$dir = Get-HuaTcDir; New-Item -ItemType Directory -Force -Path $dir | Out-Null
$dest = Join-Path $dir ("zig-" + $pin.Version + "-" + $plat)
$t = Join-Path $dir ("fetch." + [guid]::NewGuid().ToString("N")); New-Item -ItemType Directory -Force -Path $t | Out-Null
try {
    Write-Host "toolchain: fetching zig $($pin.Version) for $plat ($($pin.Size) bytes)"
    $zip = Join-Path $t "zig.zip"   # a wheel is a zip file; Expand-Archive wants the .zip name
    if ($pin.Url -like "file://*") { Copy-Item -LiteralPath ([Uri]$pin.Url).LocalPath -Destination $zip }
    else { [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12; Invoke-WebRequest -UseBasicParsing -Uri $pin.Url -OutFile $zip }
    $got = [BitConverter]::ToString([Security.Cryptography.SHA256]::Create().ComputeHash([IO.File]::ReadAllBytes($zip))).Replace("-", "").ToLower()
    if ($got -ne $pin.Sha.ToLower()) {
        [Console]::Error.WriteLine("toolchain: SHA-256 MISMATCH, nothing installed"); [Console]::Error.WriteLine("  pinned: $($pin.Sha)"); [Console]::Error.WriteLine("  got:    $got"); exit 1
    }
    $x = Join-Path $t "x"; Expand-Archive -LiteralPath $zip -DestinationPath $x
    $zig = Join-Path $x "ziglang\zig.exe"
    if (-not (Test-Path -LiteralPath $zig)) { [Console]::Error.WriteLine("toolchain: the download has no ziglang\zig.exe"); exit 1 }
    $v = (& $zig version).Trim()
    if ($v -ne $pin.Version) { [Console]::Error.WriteLine("toolchain: the unpacked compiler reports '$v', not the pinned $($pin.Version)"); exit 1 }
    Set-Content -LiteralPath (Join-Path $x ".pinned-sha256") -Value $pin.Sha -NoNewline
    if (Test-Path -LiteralPath $dest) { Remove-Item -LiteralPath $dest -Recurse -Force }
    Move-Item -LiteralPath $x -Destination $dest
    Write-Host "toolchain: installed $dest\ziglang\zig.exe"
}
finally { Remove-Item -LiteralPath $t -Recurse -Force -ErrorAction SilentlyContinue }
exit 0
