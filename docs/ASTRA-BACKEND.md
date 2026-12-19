# Astra backend work reserved for the generator owner

No change to compiler/src/codegen.hua or hua.sh is part of this work. The following designs are independent candidates. Each has a falsifiable comparison. No performance claim is inferred from a design.

## A45 — WebAssembly and browser

Start with a pure entry exported as a length-delimited input and output interface. Generate a target-specific entry shim with explicit bounds, copy input into owned values, run the rule, copy out its Result, then release temporaries. Define the permitted import set at compile time. Reject sys.files, sys.proc and other unavailable capabilities unless the embedding explicitly supplies adapters. Separate platform runtime code from the value core. Serialize Int as a lossless representation across JavaScript and keep UTF-8 byte counts distinct from Text.len. A browser UI target additionally needs an event frame entry and lifetime-owned state. Run the same pure examples under native and a WASM engine and compare status, outputs, bytes and import inventory. Report downloaded bytes and time to first result.

## A47 — Append lowering

At the existing place comparison and assignment emission sites, recognize only a local mutable Text assigned the sum of that same name and one Text expression. Initially require a literal right operand. For the general case hoist the right side once and retain aliases before moving the left value. Use hua_text_append and preserve its copy-on-write fallback. Exclude index/field targets, capability calls and repeated mutations. Test shared buffers, empty strings, multi-byte text, s = s + s, aliases retained in collections, and early returns. Compare allocator operations under profile, maximum live bytes, output and boxing modes with the optimization disabled. P101 is a suggestion, never an automatic change.

## A52 — Guarded extraction

Make a single extraction helper for each primitive in both emitters. Before unboxing any boxed expression, evaluate it exactly once, check its tag and take the matching member. Skip the guard only for known raw scalar locals and calls with a proven ABI. Audit the fallback integer reads near _int_of and arithmetic emission, not only typed calls. Preserve diagnostic code R813 and source location. Compare typed and boxed tests, inject unexpected tagged values at the runtime unit boundary, and count branches on known-raw loops. Keep the incoming checker rejections as independent first-line defenses.

## A67 — Deferred cleanup

Parse defer as a registration on the innermost lexical block. Capture argument values on registration and allow only non-fallible Nothing calls in the first trial. Associate a cleanup stack with each emitted scope. An ordinary end, return, propagated failure or absent option, break or continue drains just the scopes exited, in reverse order. Evaluate and own a returned value before draining. On loops release each iteration's saved arguments exactly once. Hook _emit_block, hoisted propagation, typed output continuations and boxed returns. A process exit or runtime fault needs an explicit policy before any cleanup guarantee extends to it. Exercise nested early exits, copied handles, alias lifetimes, zero iterations and fake file handle exhaustion. Compare cleanup-path token count and leaked handles against manual close.

## A70 — Bounded ordered parallel map

Start with a named scalar pure rule and an immutable primitive list. Reject transitive calls reaching capabilities, mutable state, plugins, or shared boxed structures. The current allocation trackers, depth stacks, fault machinery, profile hooks and text cursors must be isolated per worker before expanding the accepted subset. Partition indices over a bounded pool, publish into disjoint output slots and join before exposing the list. For failures select the earliest failing index deterministically, clean partial results, then report on the calling thread. Use a serial fallback for small inputs. Compare outputs and faults with ordinary map across worker counts, test cancellation and run thread sanitization before broader trials. Report elapsed time, memory, CPU and additional source tokens.

## Extensions to delivered trials that require backend support

- A13–A16 need source span emission for statement stepping, scope-aware local value inspection and precise return sites. Default to redaction. Existing entry hooks expose names, declaration lines and aggregate costs.
- A39 needs a separate link-time build note for embedded source/commit identity. Keep the bootstrap seed independent from the commit that contains it. Hash a canonical manifest of compiler inputs and keep the detached mapping to the commit. Compare two builds at different paths and wall clock times. On Windows also trial deterministic linker settings and verify PE bytes directly.
- A48 has a four-cursor runtime improvement. A non-allocating iterator needs a generated loop that consumes code points in place and promotes an item to owned Text if it escapes. Compare peak allocations with indexing a string and materializing .chars.
- A65 extends beyond a fails Text wrapper when a nonfallible signature must stay unchanged. A contract AST must bind arguments once, bind the final result and check postconditions before releasing temporaries on every return path. Separate proven clauses from runtime assertions and sampled tests. Use a test generator for literal boundary clauses.
- A66 erasure of domain tags after checking requires explicit ABI and JSON decisions. Test same-underlying-type swaps before lowering. Keep the current record experiment for measuring usefulness separately.
- A71 direct native generic specialization needs a canonical type key across imports and separate compilation. Intern emitted bodies by that key, reject cycles without a finite specialization and compare binary size against the explicit one-parameter source trial.
- A72 hard enforcement needs a compiler-derived transitive capability graph plus runtime confinement. A native plugin without a verified boundary remains unknown. The current lexical checks are advisory. Test unused typed parameters, aliases, f-string access, plugin dependencies and capability narrowing before treating reported absence as a guarantee.
