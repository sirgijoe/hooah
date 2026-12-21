tools/proof: proof scripts for the finish plan (E3). Run from the repo root after ./bootstrap.sh. POSIX sh; Linux and macOS.

sh tools/proof/sanitize.sh [SAMPLE]        ASan and UBSan build of the runtime, then a sample of pass fixtures (default 24).
sh tools/proof/san_compiler.sh [-j N] [MANIFEST]  The compiler itself built with ASan, UBSan and the leak check: self-compile, the manifest and the patch suites (X5).
sh tools/proof/fuzz_parse.sh [N] [SEED]    N mutants (default 2000, seed 1) through `hua.sh check`; failing inputs go to build/fuzz-crashes/.
sh tools/proof/differential.sh [MANIFEST]  pass fixtures under HUA_CC=cc and under the bundled zig; needs `sh hua.sh toolchain` first.
sh tools/proof/fuzz_typed.sh [N] [SEED]     H3: N generated programs (tools/proof/gen_typed.hua), boxed (HUA_TYPED=0) vs typed (the default) (default 500, seed 1).
sh tools/proof/nine_build.sh [N] [SEED]    H3: the same programs in every build of the nine-build list (boxed and typed; gcc -O0/-O2, clang -O2, bundled zig, -DHUA_NO_BUILTIN_OVF, UBSan); skips what is not installed.
sh tools/proof/typed_run_diff.sh [-j N]   H3: every pass and probe fixture, boxed vs typed.

Each script prints one summary line and exits 0 on PASS. Work files and logs go to build/proof/.
Not covered here: libFuzzer harnesses, plugin fuzzing (section 5).
