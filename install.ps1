# Installs Hooah for this user into %USERPROFILE%\.hooah on Windows. Needs no administrator rights.
# usage: powershell -NoProfile -ExecutionPolicy Bypass -File install.ps1
# HOOAH_BASE_URL: where the release files are (default: the latest GitHub release). file:// works too.
# It downloads hooah-windows-x86_64.sha256, then the archive that file names, and installs only when the checksum matches.
$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"

$Base = $env:HOOAH_BASE_URL
if (-not $Base) { $Base = "https://github.com/sirgijoe/hooah/releases/latest/download" }
$Base = $Base.TrimEnd('/')
$Plat = "windows-x86_64"
$Dest = Join-Path $env:USERPROFILE ".hooah"

function Get-ReleaseFile([string]$Url, [string]$Path) {
    $u = [Uri]$Url
    if ($u.IsFile) { Copy-Item -LiteralPath $u.LocalPath -Destination $Path; return }
    [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
    Invoke-WebRequest -UseBasicParsing -Uri $Url -OutFile $Path
}

# only an earlier Hooah install is ever replaced
if ((Test-Path -LiteralPath $Dest) -and -not (Test-Path -LiteralPath (Join-Path $Dest "hua.ps1"))) {
    throw "install: $Dest exists and is not a Hooah install; move it away first"
}
$T = Join-Path $env:USERPROFILE (".hooah-install." + [Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $T | Out-Null
try {
    $SumFile = Join-Path $T "sum"
    Get-ReleaseFile "$Base/hooah-$Plat.sha256" $SumFile
    $Parts = ((Get-Content -LiteralPath $SumFile -TotalCount 1) -split '\s+')
    $Want = $Parts[0]
    $File = $Parts[1]
    if ($File -notmatch "^hooah-[0-9A-Za-z._-]+-$Plat\.zip$") { throw "install: bad archive name in the checksum file: $File" }
    $Zip = Join-Path $T $File
    Get-ReleaseFile "$Base/$File" $Zip
    $Got = (Get-FileHash -LiteralPath $Zip -Algorithm SHA256).Hash
    if ($Got -ne $Want) { throw "install: SHA-256 MISMATCH, nothing installed (expected $Want, got $Got)" }

    $X = Join-Path $T "x"
    Expand-Archive -LiteralPath $Zip -DestinationPath $X
    $New = Join-Path $X ($File -replace '\.zip$', '')
    foreach ($f in "hua.exe", "hua.ps1", "bin\hua.exe") {
        if (-not (Test-Path -LiteralPath (Join-Path $New $f))) { throw "install: the archive is not a Hooah release (no $f)" }
    }
    if (Test-Path -LiteralPath $Dest) {
        # keep the plugins this user allowed with `hua trust`
        $Trust = Join-Path $Dest "plugins\trusted-local.json"
        if (Test-Path -LiteralPath $Trust) { Copy-Item -LiteralPath $Trust -Destination (Join-Path $New "plugins") }
        Move-Item -LiteralPath $Dest -Destination (Join-Path $T "old")
    }
    try { Move-Item -LiteralPath $New -Destination $Dest }
    catch {
        $Old = Join-Path $T "old"
        if (Test-Path -LiteralPath $Old) { Move-Item -LiteralPath $Old -Destination $Dest }
        throw
    }
} finally {
    Remove-Item -LiteralPath $T -Recurse -Force -ErrorAction SilentlyContinue
}
Write-Host "Installed Hooah into $Dest"
Write-Host "Hooah needs a C compiler: Visual Studio Build Tools (C++ workload), or run ``hua toolchain`` once."
Write-Host "Run this line once to add it to your PATH (new terminals pick it up):"
Write-Host '[Environment]::SetEnvironmentVariable("Path", "$env:USERPROFILE\.hooah;" + [Environment]::GetEnvironmentVariable("Path", "User"), "User")'
