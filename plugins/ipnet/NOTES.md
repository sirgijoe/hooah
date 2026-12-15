# ipnet plugin notes

## Admission check (`docs/ADMISSION.md`)
- **Passes admission:** IPv4/IPv6 parsing and RFC 5952 formatting (including `::` compression and `::ffff:a.b.c.d` IPv4-mapped addresses), CIDR masking, containment, overlap, subnet splitting, ordering, and address-scope checks cannot be built in a few lines of core Hooah. It has `needs: []`.

## Design & assumptions
- **Variant names:** Prefixed with `Ip` (`IpBadAddr`, `IpBadCidr`, `IpMismatch`, `IpMisuse`) to avoid clashes across modules.
- **Strict IPv4 octets:** Leading zeros (e.g. `01.2.3.4`) and whitespace are rejected with `IpBadAddr`.
- **Host count:** `host_count(n)` returns the total address count `2^(max_prefix - n.prefix)` (`1` for `/32` or `/128`); for IPv6 prefixes with `128 - prefix > 62`, it returns `Fail(IpMisuse(...))` rather than overflowing 64-bit signed `Int`.
- **Subnet split cap:** `split(n, new_prefix)` is capped at `4096` subnets (`new_prefix - n.prefix <= 12`).
- **`files` in `plugin.json`:** Left with placeholder hashes as instructed (`hua pin` is not run).
