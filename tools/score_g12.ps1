# One command for Joe: scores the 4B and 9B Hooah models (1-shot with one repair round) on Val-104 with the CURRENT compiler (bin\hua.exe), result files tagged g12.
# The older results (tag "fixed", Dec 7) are the comparison. Safe to re-run: existing g12 results are skipped. About 1-2 hours; overnight is fine.
#   run `tools\winverify.ps1` first so bin\hua.exe is the current compiler.
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location -LiteralPath $root
& "$root\score_models.ps1" -Models "hooah-qwen3.5:4b-2", "hooah-qwen3.5:9b-2" -Tag g12
