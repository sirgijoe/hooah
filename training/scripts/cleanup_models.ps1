# Moves old Hooah model folders into hooah-train\_to_delete (nothing is deleted).
# Run without -Go to preview; run with -Go to move.
param([switch]$Go)
$root = "C:\Users\Sirgijoe\hooah-train\out"
$trash = "C:\Users\Sirgijoe\hooah-train\_to_delete"
$moves = @(
  @{ From = "$root\hooah-v3-4b-fm";                To = "$trash\hooah-v3-4b-fm" },
  @{ From = "$root\hooah-v3-9b-fm";                To = "$trash\hooah-v3-9b-fm" },
  @{ From = "$root\hooah-v3-4b-fm-v2\merged16";    To = "$trash\hooah-v3-4b-fm-v2__merged16" },
  @{ From = "$root\hooah-v3-9b-fm-v3\merged16";    To = "$trash\hooah-v3-9b-fm-v3__merged16" }
)
if ($Go) { New-Item -ItemType Directory -Force -Path $trash | Out-Null }
foreach ($m in $moves) {
  if (-not (Test-Path $m.From)) { Write-Host "skip (missing): $($m.From)"; continue }
  $gb = [math]::Round(((Get-ChildItem $m.From -Recurse -File | Measure-Object Length -Sum).Sum) / 1GB, 2)
  if ($Go) { Move-Item -LiteralPath $m.From -Destination $m.To; Write-Host "moved $gb GB: $($m.From)" }
  else     { Write-Host "would move $gb GB: $($m.From) -> $($m.To)" }
}
