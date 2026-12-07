# Hooah design principles

Every form in the language is judged against these. They drive the look-alike table and the test
bench.

1. **Hard to write incorrect code.** Not only easy to write: the language and checker make wrong
   code fail early, with a message that says exactly what to write instead.

2. **Not confusable with another language.** If a form looks like another language's, it behaves
   the same. If it behaves differently, it looks different. Near-misses (same look, different
   meaning) are not allowed at a freeze. Measured, not assumed: the look-alike table, the borrow
   rate (borrowed diagnostics per 100 first replies) and single-form pull tests on stock and tuned
   models.

3. **Two layers of readability.** Humans skim the label, not the body (Joseph: "humans always just
   skim the titles or headlines").
   - The **label** is for people and must be crystal clear: a one-line purpose, the signature
     (what goes in, what comes out, what it can touch, how it can fail) and the `>>` tests.
   - The **body** is for the AI: it only has to be correct, cheap in tokens and not confusable.
     It does not need to be pleasant for a person to read.

4. **The label can't lie.** Unlike a comment, every part of the label is checked: the signature
   is enforced, the tests run, the one-line purpose is required. `hua outline` shows a module as
   labels only, so a reviewer can check what code does and can touch without reading bodies.

5. **Every feature earns its place** by improving at least one of: generation accuracy, tokens to
   a passing program (first reply plus fix rounds), error prevention, context use, human
   understanding of the label. Familiar forms that look and mean the same everywhere (`+` on one
   number type, `==`, `for x in xs`, calls, list literals) are kept: they cost nothing.

6. **Measure before changing; one freeze per round.** A form changes only when a number beyond
   noise says so, and changes are batched into one freeze so nothing is trained twice.

Reading quiz (bench): a non-programmer reads only the label layer of a function and answers
"what does this do?" and "is this right for <case>?".
