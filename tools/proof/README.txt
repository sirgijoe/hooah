tools/proof: proof scripts for the finish plan (E3). Run from the repo root after ./bootstrap.sh. POSIX sh; Linux and macOS.

sh tools/proof/sanitize.sh [SAMPLE]        ASan and UBSan build of the runtime, then a sample of pass fixtures (default 24).
sh tools/proof/fuzz_parse.sh [N] [SEED]    N mutants (default 2000, seed 1) through `hua.sh check`; failing inputs go to build/fuzz-crashes/.
sh tools/proof/differential.sh [MANIFEST]  pass fixtures under HUA_CC=cc and under the bundled zig; needs `sh hua.sh toolchain` first.

Each script prints one summary line and exits 0 on PASS. Work files and logs go to build/proof/.
Not covered here: sanitizing the compiler itself (X5), libFuzzer harnesses, plugin fuzzing (section 5).
