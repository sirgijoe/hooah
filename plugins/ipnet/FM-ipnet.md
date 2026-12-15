# FM-ipnet

`use ipnet` is a pure-Hooah IPv4/IPv6 address and CIDR network library. It requires no capabilities (`needs: []`) and supports strict parsing, RFC 5952 IPv6 canonical formatting (`::` compression and `::ffff:a.b.c.d`), CIDR masking, containment, overlap, network/broadcast addresses, host counts, subnet splitting, ordering, and address-scope checks.

- **Types:**
  - `Error`:
    - `IpBadAddr(why Text)` — malformed IPv4/IPv6 address, leading zeros in IPv4 octets, multiple `::`, out-of-range octet, non-hex group, or zone ID (`%`).
    - `IpBadCidr(why Text)` — malformed `addr/prefix`, prefix out of `0..32` (v4) or `0..128` (v6), or non-zero host bits in `parse_cidr_strict`.
    - `IpMismatch(why Text)` — mixing IPv4 and IPv6 in `contains`, `contains_net`, `overlaps`, or `compare_addr`.
    - `IpMisuse(why Text)` — `broadcast_addr` on IPv6, `host_count` > `2^62`, or `split` with invalid `new_prefix` or > `4096` subnets.
  - `Addr`: `is_v6 Bool`, `bytes [Int]` (4 bytes for IPv4, 16 bytes for IPv6).
  - `Net`: `addr Addr` (masked network address), `prefix Int`.

- **Parsing & Formatting:**
  - `parse_addr(s Text) Addr fails Error`, `format_addr(a Addr) Text`.
  - `parse_cidr(s Text) Net fails Error` (masks host bits), `parse_cidr_strict(s Text) Net fails Error` (rejects non-zero host bits), `format_cidr(n Net) Text`.

- **Network & Address Operations:**
  - `contains(n Net, a Addr) Bool fails Error`, `contains_net(outer Net, inner Net) Bool fails Error`, `overlaps(a Net, b Net) Bool fails Error`.
  - `network_addr(n Net) Addr`, `broadcast_addr(n Net) Addr fails Error` (IPv4 only).
  - `host_count(n Net) Int fails Error`, `split(n Net, new_prefix Int) [Net] fails Error` (capped at 4096 subnets).
  - `compare_addr(a Addr, b Addr) Int fails Error` (`-1`, `0`, or `1`).

- **Classification & Errors:**
  - `is_v4(a Addr) Bool`, `is_v6(a Addr) Bool`, `is_private(a Addr) Bool`, `is_loopback(a Addr) Bool`, `is_link_local(a Addr) Bool`, `is_multicast(a Addr) Bool`, `is_unspecified(a Addr) Bool`, `is_v4_mapped(a Addr) Bool`.
  - `error_text(e Error) Text`.

- **Not supported:** DNS resolution, IPv6 zone IDs (`%eth0`), routing tables, `split` beyond 4096 subnets.

- **Common mistakes:**
  - Mixing IPv4 and IPv6 in `contains` or `overlaps` (returns `Fail(IpMismatch(...))`).
  - Calling `broadcast_addr` on an IPv6 `Net` (returns `Fail(IpMisuse(...))`).
  - Passing leading-zero IPv4 octets like `010.0.0.1` (rejected with `IpBadAddr`).
  - Calling `host_count` on an IPv6 `/32` (`128 - 32 = 96 > 62` -> `Fail(IpMisuse(...))`).

### Examples

1. Containment check:
```
use ipnet

rule check_access(cidr_str Text, ip_str Text) Bool fails ipnet.Error
    net = ipnet.parse_cidr(cidr_str)?
    addr = ipnet.parse_addr(ip_str)?
    ipnet.contains(net, addr)
end

>> check_access("10.0.0.0/8", "10.42.1.9") == Pass(true)
>> check_access("10.0.0.0/8", "192.168.1.1") == Pass(false)
```

2. Error handling with `parse_cidr_strict`:
```
use ipnet

rule safe_parse(s Text) Text
    when ipnet.parse_cidr_strict(s)
        Fail(e) => ipnet.error_text(e)
        Pass(n) => ipnet.format_cidr(n)
    end
end

>> safe_parse("10.0.0.1/8") == "bad cidr: CIDR `10.0.0.1/8` has non-zero host bits"
>> safe_parse("10.0.0.0/8") == "10.0.0.0/8"
>> safe_parse("999.0.0.1/8").starts_with("bad address:")
```

3. Subnet splitting:
```
use ipnet

rule split_demo() [Text] fails ipnet.Error
    net = ipnet.parse_cidr("192.168.0.0/24")?
    subs = ipnet.split(net, 26)?
    out = [Text]()
    each s from subs
        out.add(ipnet.format_cidr(s))
    end
    Pass(out)
end

>> split_demo() == Pass(["192.168.0.0/26", "192.168.0.64/26", "192.168.0.128/26", "192.168.0.192/26"])
```

4. IPv6 canonical formatting and classification:
```
use ipnet

rule v6_canon(s Text) Text
    when ipnet.parse_addr(s)
        Fail(e) => ipnet.error_text(e)
        Pass(a) => f"{ipnet.format_addr(a)} mapped={ipnet.is_v4_mapped(a)} ll={ipnet.is_link_local(a)}"
    end
end

>> v6_canon("2001:0db8:0000:0000::1") == "2001:db8::1 mapped=false ll=false"
>> v6_canon("::ffff:192.0.2.1") == "::ffff:192.0.2.1 mapped=true ll=false"
>> v6_canon("fe80::1") == "fe80::1 mapped=false ll=true"
```
