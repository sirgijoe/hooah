$ErrorActionPreference = 'Stop'
$root = (Get-Item $PSScriptRoot).Parent.Parent.Parent.FullName
$launcher = Join-Path $root 'hua.cmd'
$fixture = Join-Path $PSScriptRoot 'program.hua'
$r = & $launcher inspect $fixture --json
if ($LASTEXITCODE -ne 0) { throw 'inspect command unavailable' }
if (($r | ConvertFrom-Json).examples -ne 1) { throw 'wrong label count' }
$r = & $launcher check --json $fixture
if ($LASTEXITCODE -ne 0 -or ($r | ConvertFrom-Json).diagnostics.Count -ne 0) { throw 'check --json failed' }
$r = & $launcher check $fixture
if ($LASTEXITCODE -ne 0 -or ($r -join ' ') -notmatch 'checked cleanly') { throw 'native check failed' }
Write-Output 'Windows routing and default native check passed'
