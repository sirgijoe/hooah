# FM-uuid

`use uuid` makes version-4 UUIDs (RFC 4122) and checks UUID text. Only `v4` takes a capability: `source rand.Source` (pass `sys.random`). Everything else is pure.

```
use uuid

rule main(sys) fails Text
    id = uuid.v4(sys.random)
    ver = uuid.version(id)?
    sys.print([id, f"version {ver}"])
end
```

- `v4(source rand.Source) Text`: a new random version-4 UUID in canonical form: lowercase, 8-4-4-4-12 with dashes, version digit `4`, variant digit one of `8 9 a b`. Each call draws 16 bytes from the source, so one source gives a new id each call.
- `parse(text) -> Text fails Text`: returns the canonical lowercase text. Accepts upper or lower case and only the 36-character dashed form. Braces, a `urn:uuid:` prefix and the 32-character form without dashes are errors, and so are spaces. A failure is a sentence ready to print: `a UUID has 36 characters, got 35`, `expected '-' at position 9, got '_'`, `'g' at position 1 is not a hex digit` (positions count from 1).
- `is_valid(text) -> Bool`: true when `parse` succeeds. Any version and any variant bits count as valid.
- `version(text) -> Int fails Text`: the version digit of a valid UUID (`4` for v4). Fails with the same message as `parse`.
- `nil() -> Text`: `00000000-0000-0000-0000-000000000000`.

Tests: `tests/all.hua` (parse, case, length, dashes, hex, version, nil, v4 with `rand.fake(seed)`) and `tests/use_uuid.hua` (a program; run it with `sys.random`).

- A random source is faked in tests with `rand.fake(seed)`: the same seed gives the same ids.
- Not in v0.1: v1, v3, v5, v6, v7 (time or name based); no generation of other versions; no check of the variant bits in `is_valid`; no uppercase output; no conversion to or from the 16-byte form.
