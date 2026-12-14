#!/usr/bin/env python3
"""gen_fixtures.py <rec dir> NAME...: turns the proxy logs <rec dir>/1.log, 2.log, ... into Hooah constants on stdout.
Connection i is named NAME_i. A conversation is cut into steps at every ReadyForQuery; step k of NAME has the constants
NAME_k_C (what the client sent in that step) and NAME_k_S (what the server answered), both as lower case hex text.
A leading SSLRequest and its one-byte answer are step 0 when present; a trailing Terminate is a step with an empty NAME_k_S."""
import sys, os

def read_log(path):
    out = []
    for line in open(path):
        tag, _, hx = line.strip().partition(" ")
        out.append((tag, bytes.fromhex(hx)))
    return out

def steps(chunks):
    res = []; cur_c = b""; sbuf = b""; cur_s = b""; first = True; ssl_pending = False
    for tag, data in chunks:
        if tag == "C":
            if first and data[:8] == bytes.fromhex("0000000804d2162f"):
                ssl_pending = True
            cur_c += data; first = False
            continue
        sbuf += data
        if ssl_pending:                       # the one byte answer to the SSLRequest ends step 0
            res.append((cur_c, sbuf[:1])); cur_c = b""; sbuf = sbuf[1:]; ssl_pending = False; cur_s = b""
        while True:
            if len(sbuf) < 5: break
            ln = int.from_bytes(sbuf[1:5], "big")
            if len(sbuf) < 1 + ln: break
            msg = sbuf[:1 + ln]; sbuf = sbuf[1 + ln:]; cur_s += msg
            if msg[:1] == b"Z":
                res.append((cur_c, cur_s)); cur_c = b""; cur_s = b""
    if sbuf: cur_s += sbuf
    if cur_c or cur_s: res.append((cur_c, cur_s))
    return res

rec_dir, names = sys.argv[1], sys.argv[2:]
print("// Real conversations with a PostgreSQL server, recorded through a logging proxy (compiler/tests/postgres_plugin/record_fixtures.sh).")
print("// NAME_k_C is what the client sent in step k, NAME_k_S what the server answered, as lower case hex. Do not edit by hand.")
print("// A step ends at a ReadyForQuery; step 0 of a login holds the startup message, the whole login and the first ReadyForQuery.")
for i, name in enumerate(names, 1):
    p = os.path.join(rec_dir, f"{i}.log")
    if not os.path.exists(p):
        sys.exit(f"missing log {p}")
    for k, (c, s) in enumerate(steps(read_log(p))):
        print(f'{name}_{k}_C = "{c.hex()}"')
        print(f'{name}_{k}_S = "{s.hex()}"')
