# FM-dns

`use dns` looks up DNS records at the name servers of this computer, or at servers you name. It is for records (`MX`, `TXT`, `SRV`, ..) and for finding all addresses; to connect to a host you need no lookup (`n.connect("example.com:443", ms)`).

- `dns.open(n, rng)` -> `dns.Resolver fails dns.Error`: `n` is `sys.net` (`net.Net`), `rng` is `sys.random` (`rand.Source`). Reads which servers this computer uses, best first (`r.servers`).
- `dns.with_servers(n, rng, servers [Text])` -> `Resolver fails Error`: `"1.1.1.1"`, `"127.0.0.1:5353"`, `"2606:4700::1111"`, `"[::1]:5353"`.
- `dns.with_limits(r, timeout_ms, tries)` -> `Resolver`: how long one server gets for one try (2000) and how often the list is gone through (2). All servers silent: `timeout_ms * tries * servers`.
- `dns.fake(routes)` -> `Resolver` without a network: `dns.fake({"example.com A": ["192.0.2.1"], "example.com MX": ["10 mx.example.com"]})`. A name with no entry of any kind is `DnsNoName`. `dns.fake_failing(why)` -> `Resolver` whose lookups all fail.
- `dns.addresses(r, host)` -> `[Text] fails Error`: every address, IPv4 first; a host that is an address comes back as it is.
- `dns.mail(r, domain)` -> `[dns.Mail] fails Error` (`.priority Int`, `.host Text`), the server to try first at the start; host `.` = takes no mail.
- `dns.texts(r, name)` -> `[Text] fails Error` (TXT). `dns.hosts(r, ip)` -> `[Text] fails Error`: the names of an address (`dns.reverse_name(ip)` is the name it asks for).
- `dns.services(r, "_imaps._tcp.example.com")` -> `[dns.Service] fails Error` (`.priority`, `.weight`, `.port`, `.host`), in the order to try them.
- `dns.lookup(r, name, kind)` -> `[dns.Record] fails Error` (`.name`, `.kind`, `.ttl Int` seconds, `.value Text`); `kind` is `"A"`, `"AAAA"`, `"CNAME"`, `"MX"`, `"TXT"`, `"SRV"`, `"NS"`, `"PTR"`, `"SOA"` or `"CAA"`. The value is written as in a zone file (`"10 mx.example.com"`); a byte that is not text is `\DDD`. CNAMEs are followed.
- An empty list: the name exists and has no such record. `Error`: `DnsNoName(name)` (no such name), `DnsFailed(name, why)` (no server gave an answer; `why` names each), `DnsBadInput(why)`, `DnsNoServers(why)`; `dns.error_text(e)` -> `Text`.
- Not done: the hosts file, search domains (`printer` is asked as `printer`), a cache, DNSSEC, DNS over HTTPS or TLS, international names (write the `xn--` form), servers with a zone (`fe80::1%eth0`). `localhost` is answered without a server. On a Mac with a VPN that has its own servers for some names, only those in `/etc/resolv.conf` are asked.

```
use dns

rule first_mx(r dns.Resolver, domain Text) Text fails dns.Error
    all = dns.mail(r, domain)?
    if all.is_empty
        return Pass("no mail")
    end
    Pass(all[0].host)
end

rule main(sys) fails Text
    r = dns.open(sys.net, sys.random).or_err("no DNS server")?
    when first_mx(r, "example.com")
        Pass(host) => sys.print(host)
        Fail(e) => sys.warn(dns.error_text(e))
    end
    Pass(Nothing)
end

>> first_mx(dns.fake({"a.test MX": ["20 b.a.test", "10 m.a.test"]}), "a.test") == Pass("m.a.test")
>> first_mx(dns.fake({"a.test A": ["192.0.2.1"]}), "a.test") == Pass("no mail")
```
