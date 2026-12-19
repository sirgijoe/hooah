# Hooah vs Python bake-off, scorecard (Haiku, compiler 6d3b3bb, 111 runs, 3 seeds except XS/S)

Net tokens = harness subagent_tokens minus the per-arm fixed overhead (py 72,245; py_edit 72,183; hooah 72,220). Hooah is charged for all manual and tool output; Python for all file reads. Pass = hidden new+regression tests on the final files (uncapped re-check). Per-run data: LEDGER_MATRIX.tsv.

```
== XS
  py       runs= 1 pass= 1 net-tokens median=   4531 min=  4531 max=  4531 calls= 4.0
  py_edit  runs= 1 pass= 1 net-tokens median=   5272 min=  5272 max=  5272 calls= 5.0
  hooah    runs= 1 pass= 1 net-tokens median=   7268 min=  7268 max=  7268 calls= 4.0
  hooah vs py: +60% median
  hooah vs py_edit: +38% median
== S
  py       runs= 3 pass= 3 net-tokens median=  12939 min=  5870 max= 13125 calls= 5.0
  py_edit  runs= 3 pass= 3 net-tokens median=  13807 min=  6562 max= 16370 calls= 5.7
  hooah    runs= 3 pass= 3 net-tokens median=  15900 min=  9185 max= 38437 calls= 5.7
  hooah vs py: +23% median
  hooah vs py_edit: +15% median
== M
  py       runs= 9 pass= 9 net-tokens median=  13690 min=  5273 max= 20166 calls= 6.1
  py_edit  runs= 9 pass= 9 net-tokens median=  10822 min=  5510 max= 15776 calls= 5.4
  hooah    runs= 9 pass= 9 net-tokens median=  16143 min= 12216 max= 22457 calls= 5.7
  hooah vs py: +18% median
  hooah vs py_edit: +49% median
== L
  py       runs= 9 pass= 9 net-tokens median=  27104 min= 20079 max= 42997 calls= 8.1
  py_edit  runs= 9 pass= 9 net-tokens median=  38082 min= 14255 max= 65863 calls= 8.7
  hooah    runs= 9 pass= 9 net-tokens median=  31362 min= 15187 max= 51660 calls= 6.9
  hooah vs py: +16% median
  hooah vs py_edit: -18% median
== P
  py       runs=12 pass=12 net-tokens median=  33638 min= 27863 max= 51866 calls= 7.4
  py_edit  runs=12 pass=12 net-tokens median=  32333 min= 27122 max= 53481 calls= 7.1
  hooah    runs=12 pass=12 net-tokens median=  32205 min= 10797 max= 78182 calls=11.1
  hooah vs py: -4% median
  hooah vs py_edit: -0% median
== G2
  py       runs= 3 pass= 3 net-tokens median=  38306 min= 35378 max= 41038 calls= 6.7
  py_edit  runs= 3 pass= 3 net-tokens median=  38247 min= 32124 max= 40658 calls= 6.3
  hooah    runs= 3 pass= 3 net-tokens median=  52581 min= 43295 max= 62987 calls= 8.7
  hooah vs py: +37% median
  hooah vs py_edit: +37% median
-- N-SMALL
  py       runs= 1 pass= 1 net-tokens median=   4531 min=  4531 max=  4531 calls= 4.0
  py_edit  runs= 1 pass= 1 net-tokens median=   5272 min=  5272 max=  5272 calls= 5.0
  hooah    runs= 1 pass= 1 net-tokens median=   7268 min=  7268 max=  7268 calls= 4.0
  hooah vs py: +60% median
  hooah vs py_edit: +38% median
-- N-REF
  py       runs= 1 pass= 1 net-tokens median=   5870 min=  5870 max=  5870 calls= 6.0
  py_edit  runs= 1 pass= 1 net-tokens median=   6562 min=  6562 max=  6562 calls= 6.0
  hooah    runs= 1 pass= 1 net-tokens median=   9185 min=  9185 max=  9185 calls= 4.0
  hooah vs py: +56% median
  hooah vs py_edit: +40% median
-- G1
  py       runs= 1 pass= 1 net-tokens median=  12939 min= 12939 max= 12939 calls= 4.0
  py_edit  runs= 1 pass= 1 net-tokens median=  13807 min= 13807 max= 13807 calls= 5.0
  hooah    runs= 1 pass= 1 net-tokens median=  38437 min= 38437 max= 38437 calls= 9.0
  hooah vs py: +197% median
  hooah vs py_edit: +178% median
-- BH-S
  py       runs= 1 pass= 1 net-tokens median=  13125 min= 13125 max= 13125 calls= 5.0
  py_edit  runs= 1 pass= 1 net-tokens median=  16370 min= 16370 max= 16370 calls= 6.0
  hooah    runs= 1 pass= 1 net-tokens median=  15900 min= 15900 max= 15900 calls= 4.0
  hooah vs py: +21% median
  hooah vs py_edit: -3% median
-- N-LARGE
  py       runs= 3 pass= 3 net-tokens median=   5300 min=  5273 max= 20166 calls= 4.7
  py_edit  runs= 3 pass= 3 net-tokens median=   5731 min=  5510 max=  9464 calls= 4.7
  hooah    runs= 3 pass= 3 net-tokens median=  19978 min= 12216 max= 20417 calls= 4.7
  hooah vs py: +277% median
  hooah vs py_edit: +249% median
-- SLICE-M
  py       runs= 3 pass= 3 net-tokens median=  13690 min= 12794 max= 16744 calls= 6.3
  py_edit  runs= 3 pass= 3 net-tokens median=  13943 min= 13601 max= 15776 calls= 5.7
  hooah    runs= 3 pass= 3 net-tokens median=  16968 min= 13037 max= 22457 calls= 7.3
  hooah vs py: +24% median
  hooah vs py_edit: +22% median
-- SILENT-M
  py       runs= 3 pass= 3 net-tokens median=  13955 min= 10363 max= 15646 calls= 7.3
  py_edit  runs= 3 pass= 3 net-tokens median=  10822 min= 10776 max= 14183 calls= 6.0
  hooah    runs= 3 pass= 3 net-tokens median=  14721 min= 13510 max= 16143 calls= 5.0
  hooah vs py: +5% median
  hooah vs py_edit: +36% median
-- LF-E
  py       runs= 3 pass= 3 net-tokens median=  20575 min= 20079 max= 23896 calls= 6.0
  py_edit  runs= 3 pass= 3 net-tokens median=  22608 min= 21405 max= 23010 calls= 6.0
  hooah    runs= 3 pass= 3 net-tokens median=  23125 min= 22811 max= 23181 calls= 5.0
  hooah vs py: +12% median
  hooah vs py_edit: +2% median
-- LF-R1
  py       runs= 3 pass= 3 net-tokens median=  27104 min= 24802 max= 31262 calls= 7.0
  py_edit  runs= 3 pass= 3 net-tokens median=  38082 min= 14255 max= 39853 calls= 5.7
  hooah    runs= 3 pass= 3 net-tokens median=  31362 min= 15187 max= 43462 calls= 6.7
  hooah vs py: +16% median
  hooah vs py_edit: -18% median
-- LF-BH
  py       runs= 3 pass= 3 net-tokens median=  39103 min= 38325 max= 42997 calls=11.3
  py_edit  runs= 3 pass= 3 net-tokens median=  61814 min= 51803 max= 65863 calls=14.3
  hooah    runs= 3 pass= 3 net-tokens median=  47647 min= 47039 max= 51660 calls= 9.0
  hooah vs py: +22% median
  hooah vs py_edit: -23% median
-- P-E1
  py       runs= 3 pass= 3 net-tokens median=  31259 min= 30423 max= 50338 calls= 8.7
  py_edit  runs= 3 pass= 3 net-tokens median=  30008 min= 29314 max= 32394 calls= 7.0
  hooah    runs= 3 pass= 3 net-tokens median=  33123 min= 29491 max= 40279 calls=10.3
  hooah vs py: +6% median
  hooah vs py_edit: +10% median
-- P-E2
  py       runs= 3 pass= 3 net-tokens median=  29024 min= 27863 max= 30197 calls= 5.7
  py_edit  runs= 3 pass= 3 net-tokens median=  27529 min= 27122 max= 29309 calls= 6.0
  hooah    runs= 3 pass= 3 net-tokens median=  27620 min= 10797 max= 28995 calls= 7.0
  hooah vs py: -5% median
  hooah vs py_edit: +0% median
-- P-E3
  py       runs= 3 pass= 3 net-tokens median=  34064 min= 33211 max= 44865 calls= 5.7
  py_edit  runs= 3 pass= 3 net-tokens median=  33564 min= 32272 max= 35892 calls= 5.3
  hooah    runs= 3 pass= 3 net-tokens median=  31513 min= 30466 max= 32897 calls= 6.7
  hooah vs py: -7% median
  hooah vs py_edit: -6% median
-- P-BH
  py       runs= 3 pass= 3 net-tokens median=  46300 min= 45333 max= 51866 calls= 9.7
  py_edit  runs= 3 pass= 3 net-tokens median=  50635 min= 44803 max= 53481 calls=10.0
  hooah    runs= 3 pass= 3 net-tokens median=  59092 min= 53711 max= 78182 calls=20.3
  hooah vs py: +28% median
  hooah vs py_edit: +17% median
-- G2
  py       runs= 3 pass= 3 net-tokens median=  38306 min= 35378 max= 41038 calls= 6.7
  py_edit  runs= 3 pass= 3 net-tokens median=  38247 min= 32124 max= 40658 calls= 6.3
  hooah    runs= 3 pass= 3 net-tokens median=  52581 min= 43295 max= 62987 calls= 8.7
  hooah vs py: +37% median
  hooah vs py_edit: +37% median
== ALL
  py       runs=37 pass=37 net-tokens median=  27863 min=  4531 max= 51866 calls= 6.9
  py_edit  runs=37 pass=37 net-tokens median=  27529 min=  5272 max= 65863 calls= 6.8
  hooah    runs=37 pass=37 net-tokens median=  28995 min=  7268 max= 78182 calls= 7.9
  hooah vs py: +4% median
  hooah vs py_edit: +5% median
```
