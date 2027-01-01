#!/usr/bin/env python3
"""Generate compiler-verified Hooah capability training rows (regex, http, proc, env, [T]?, fields)
and merge them with hooah_train_3.jsonl -> hooah_train_4.jsonl.
Every emitted positive program is compiled + executed via bin/hua.exe test + cl.exe.
Every emitted repair row's broken draft is compiled/tested first so the feedback message is real.
"""
import json
import os
import re
import shutil
import subprocess
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
HUA_EXE_EXE = os.path.join(ROOT, "bin", "hua.exe")
RT_DIR = os.path.join(ROOT, "compiler", "runtime")
FM_PATH = os.path.join(ROOT, "docs", "FM.md")
BASE_ROWS = os.path.join(ROOT, "training", "data", "hooah_train_3.jsonl")
OUT_CAP_ONLY = os.path.join(ROOT, "training", "data", "hooah_capability_only.jsonl")
OUT_V4 = os.path.join(ROOT, "training", "data", "hooah_train_4.jsonl")


def load_fm_sections():
    txt = open(FM_PATH, encoding="utf-8").read()
    sections = {}
    cur = None
    buf = []
    for ln in txt.splitlines():
        if ln.startswith("## "):
            if cur:
                sections[cur] = "\n".join(buf).strip()
            cur = ln[3:].strip()
            buf = [ln]
        elif cur:
            buf.append(ln)
    if cur:
        sections[cur] = "\n".join(buf).strip()
    return sections


def build_system_prompt(sections, code: str) -> str:
    parts = [
        "You are a careful Hooah programmer. Write clean, tested Hooah code following the Field Manual sections below. Reply with one fenced ```hua code block and nothing else.",
        sections["FM Core (Always Loaded)"],
    ]
    if any(k in code for k in ("data ", "choice ", "when ")):
        parts.append(sections["FM Data & Choice"])
    if any(k in code for k in ("fails ", "Pass(", "Fail(", "Hold(", "Absent", ".or(", ".or_err(", ".ok_or(", "?")):
        parts.append(sections["FM Errors & Options"])
    if any(k in code for k in ("[", "{", ".sorted", ".reversed", ".unique", ".concat", ".min", ".max", ".sum", ".split", ".words", ".pad_start")):
        parts.append(sections["FM Containers & Sorting"])
    if any(k in code for k in ("sys.", "io.", "fs.", "json.", "csv.", "path.", "time.", "rand.", "ai.", "regex.", "http.", "proc.")):
        parts.append(sections["FM Capabilities & Stdlib"])
    return "\n\n".join(parts)


def make_user_prompt(desc: str, code: str) -> str:
    lines = ["Task:", desc, "\nExamples (every `>>` assertion must pass):"]
    tests = [ln.strip() for ln in code.splitlines() if ln.strip().startswith(">>")]
    lines.extend(tests[:8])
    lines.append("\nRules:")
    lines.append("- Use Hooah syntax (`rule`, `data`, `choice`, `when`, `each .. from`, explicit `end`, `Pass`/`Fail`/`Hold`/`Absent`, `fails`, and `div` vs `/`).")
    lines.append("- Reply with the whole file in one ```hua fenced block and nothing else.")
    return "\n".join(lines)


def run_hua_test(code: str, work_dir: str, stem: str):
    """Return (status, msg): status in {'PASS', 'HUA_FAIL', 'CL_FAIL', 'TEST_FAIL'}."""
    hua_p = os.path.join(work_dir, f"{stem}.hua")
    gen_c = os.path.join(work_dir, f"{stem}.gen.c")
    exe_p = os.path.join(work_dir, f"{stem}_test.exe")
    with open(hua_p, "w", encoding="utf-8", newline="\n") as f:
        f.write(code.rstrip() + "\n")
    p1 = subprocess.run([HUA_EXE_EXE, "test", hua_p, gen_c], capture_output=True, text=True, timeout=15)
    if p1.returncode != 0:
        err = (p1.stdout + "\n" + p1.stderr).strip()
        return "HUA_FAIL", err or f"hua exited {p1.returncode}"
    p2 = subprocess.run(
        ["cl", "/nologo", "/W3", "/O2", "/std:c11", f"/I{RT_DIR}", gen_c,
         os.path.join(RT_DIR, "hua_rt.c"), f"/Fe:{exe_p}", f"/Fo:{work_dir}\\",
         "/link", "/STACK:16777216"],
        capture_output=True, text=True, timeout=30
    )
    if p2.returncode != 0:
        err = (p2.stdout + "\n" + p2.stderr).strip()
        return "CL_FAIL", err or f"cl exited {p2.returncode}"
    p3 = subprocess.run([exe_p], capture_output=True, text=True, timeout=15)
    if p3.returncode != 0:
        fails = [ln.strip() for ln in (p3.stdout + "\n" + p3.stderr).splitlines() if ln.strip().startswith("FAIL")]
        msg = "\n".join(fails[:6]) if fails else (p3.stdout + "\n" + p3.stderr).strip()
        return "TEST_FAIL", msg or f"test exited {p3.returncode}"
    return "PASS", p3.stdout.strip()


PROGRAMS = [
    ("regex-semver",
     "Write `parse_semver(s Text)` using `regex` to validate strict `MAJOR.MINOR.PATCH` versions (no leading zeros unless single `0`) and return `SemVer(major Int, minor Int, patch Int) fails Text`.",
     r"""use regex

data SemVer
    major Int
    minor Int
    patch Int
end

>> parse_semver("1.2.10").is_pass
>> parse_semver("0.0.1").is_pass
>> parse_semver("01.2.3").is_fail
>> parse_semver("1.2").is_fail
rule parse_semver(s Text) SemVer fails Text
    ok = regex.matches("^(0|[1-9]\\d*)\\.(0|[1-9]\\d*)\\.(0|[1-9]\\d*)$", s).or_err("bad pattern")?
    if not ok
        return Fail(f"invalid semver: {s}")
    end
    parts = regex.split("\\.", s).or_err("bad pattern")?
    maj = Int(parts[0]).ok_or("bad major")?
    min = Int(parts[1]).ok_or("bad minor")?
    pat = Int(parts[2]).ok_or("bad patch")?
    Pass(SemVer(maj, min, pat))
end"""),

    ("regex-email",
     "Write `is_valid_email(s Text) Bool` and `extract_emails(txt Text) [Text]` using `regex`.",
     r"""use regex

>> is_valid_email("ada@example.org") == true
>> is_valid_email("bad@@host") == false
>> is_valid_email("no-domain@") == false
rule is_valid_email(s Text) Bool
    regex.matches("^[A-Za-z0-9._+-]+@[A-Za-z0-9-]+(\\.[A-Za-z0-9-]+)+$", s).or(false)
end

>> extract_emails("Ping a@x.io and b.2@y.co.uk!") == ["a@x.io", "b.2@y.co.uk"]
>> extract_emails("none here") == [Text]()
rule extract_emails(txt Text) [Text]
    regex.find_all("[A-Za-z0-9._+-]+@[A-Za-z0-9-]+(\\.[A-Za-z0-9-]+)+", txt).or([Text]())
end"""),

    ("regex-redact",
     "Write `redact_secrets(log Text) Text` using `regex.replace` to mask SSNs (`123-45-6789` -> `***-**-****`), API tokens (`tok_[A-Za-z0-9]+` -> `[TOKEN]`), and collapse runs of whitespace into a single space.",
     r"""use regex

>> redact_secrets("user   tok_abc99  ssn 123-45-6789") == "user [TOKEN] ssn ***-**-****"
>> redact_secrets("clean\t\tline") == "clean line"
rule redact_secrets(log Text) Text
    s = regex.replace("tok_[A-Za-z0-9]+", log, "[TOKEN]").or(log)
    s = regex.replace("\\d{3}-\\d{2}-\\d{4}", s, "***-**-****").or(s)
    regex.replace("\\s+", s, " ").or(s).trim
end"""),

    ("regex-kv-log",
     "Write `parse_kv_tags(line Text) {Text: Text}` using `regex.find_all` and `regex.split` to extract `key=value` pairs from a log line.",
     r"""use regex

>> parse_kv_tags("ts=100 level=WARN msg=retry-ok") == {"ts": "100", "level": "WARN", "msg": "retry-ok"}
>> parse_kv_tags("no tags here") == {Text: Text}()
rule parse_kv_tags(line Text) {Text: Text}
    out = {Text: Text}()
    pairs = regex.find_all("[A-Za-z_][A-Za-z0-9_]*=[^\\s]+", line).or([Text]())
    each p from pairs
        idx = p.index_of("=")
        when idx
            Hold(i) =>
                k = p[0..i]
                v = p[i + 1..p.len]
                out[k] = v
            Absent => _ = 0
        end
    end
    out
end"""),

    ("regex-hashtags",
     "Write `unique_hashtags(post Text) [Text]` using `regex.find_all` to return sorted lowercase unique `#tag` identifiers.",
     r"""use regex

>> unique_hashtags("Launch #Hooah and #AI with #hooah today!") == ["#ai", "#hooah"]
>> unique_hashtags("plain text") == [Text]()
rule unique_hashtags(post Text) [Text]
    raw = regex.find_all("#[A-Za-z][A-Za-z0-9_]*", post).or([Text]())
    low = [Text]()
    each t from raw
        low.add(t.lower)
    end
    low.unique.sorted
end"""),

    ("regex-dates",
     "Write `find_iso_dates(txt Text) [Text]` and `first_iso_date(txt Text) Text?` using `regex`.",
     r"""use regex

>> find_iso_dates("start 2026-01-05 end 2026-12-31 bad 26-1-1") == ["2026-01-05", "2026-12-31"]
rule find_iso_dates(txt Text) [Text]
    regex.find_all("\\d{4}-\\d{2}-\\d{2}", txt).or([Text]())
end

>> first_iso_date("due 2026-12-05!") == Hold("2026-12-05")
>> first_iso_date("no date").is_absent
rule first_iso_date(txt Text) Text?
    regex.find("\\d{4}-\\d{2}-\\d{2}", txt).or(Absent)
end"""),

    ("regex-csv-tokens",
     "Write `split_fields(line Text) [Text]` using `regex.split` on commas or semicolons with surrounding spaces, and `strip_digits(s Text) Text` using `regex.replace`.",
     r"""use regex

>> split_fields("alpha, beta ;  gamma ,delta") == ["alpha", "beta", "gamma", "delta"]
rule split_fields(line Text) [Text]
    regex.split("\\s*[,;]\\s*", line.trim).or([line.trim])
end

>> strip_digits("room 404B floor 2") == "room B floor "
rule strip_digits(s Text) Text
    regex.replace("\\d+", s, "").or(s)
end"""),

    ("http-json-fetch",
     "Write `fetch_user_name(client http.Client, url Text) Text fails Text` using `http` and `json` (`json.parse<User>`), tested with `http.fake`.",
     r"""use http
use json

data User
    id Int
    name Text
end

>> fetch_user_name(http.fake({"https://api.test/u/1": "{\"id\": 1, \"name\": \"Ada\"}"}), "https://api.test/u/1") == Pass("Ada")
>> fetch_user_name(http.fake({Text: Text}()), "https://api.test/missing").is_fail
rule fetch_user_name(client http.Client, url Text) Text fails Text
    res = client.get(url)?
    if not res.ok
        return Fail(f"HTTP {res.status}")
    end
    u = json.parse<User>(res.body).or_err("bad json")?
    Pass(u.name)
end"""),

    ("http-health-check",
     "Write `check_endpoints(client http.Client, urls [Text]) [Text]` returning lines `\"UP: <url>\"` or `\"DOWN: <url>\"` using `http.fake` tests.",
     r"""use http

>> check_endpoints(http.fake({"https://a.test/health": "ok"}), ["https://a.test/health", "https://b.test/health"]) == ["UP: https://a.test/health", "DOWN: https://b.test/health"]
rule check_endpoints(client http.Client, urls [Text]) [Text]
    out = [Text]()
    each u from urls
        res = client.get(u)
        when res
            Pass(r) =>
                if r.ok
                    out.add(f"UP: {u}")
                else
                    out.add(f"DOWN: {u}")
                end
            Fail(_) => out.add(f"DOWN: {u}")
        end
    end
    out
end"""),

    ("http-post-webhook",
     "Write `post_event(client http.Client, url Text, event Text, count Int) Int fails Text` using `http.Client.post` and `json.emit`, tested with `http.fake`.",
     r"""use http
use json

data Payload
    event Text
    count Int
end

>> post_event(http.fake({"https://hooks.test/ev": "accepted"}), "https://hooks.test/ev", "deploy", 3) == Pass(200)
>> post_event(http.fake({Text: Text}()), "https://hooks.test/nope", "deploy", 1).is_fail
rule post_event(client http.Client, url Text, event Text, count Int) Int fails Text
    body = json.emit(Payload(event, count))
    res = client.post(url, body, "application/json")?
    if not res.ok
        return Fail(f"webhook failed: {res.status}")
    end
    Pass(res.status)
end"""),

    ("http-regex-scrape",
     "Write `extract_prices(client http.Client, url Text) [Text] fails Text` using `http` and `regex.find_all` to pull all `$NN.NN` prices from an HTTP response body.",
     r"""use http
use regex

>> extract_prices(http.fake({"https://shop.test": "Hat $19.95, Mug $8.50!"}), "https://shop.test") == Pass(["$19.95", "$8.50"])
>> extract_prices(http.fake({Text: Text}()), "https://shop.test/404").is_fail
rule extract_prices(client http.Client, url Text) [Text] fails Text
    res = client.get(url)?
    if not res.ok
        return Fail(f"status {res.status}")
    end
    prices = regex.find_all("\\$\\d+\\.\\d{2}", res.body).or_err("bad pattern")?
    Pass(prices)
end"""),

    ("proc-version-check",
     "Write `parse_tool_version(runner proc.Runner, cmd Text) Text fails Text` using `proc` and `regex.find` to extract the version string from command stdout, tested with `proc.fake`.",
     r"""use proc
use regex

>> parse_tool_version(proc.fake({"hua --version": "hua v1.4.2 (win64)\n"}), "hua --version") == Pass("1.4.2")
>> parse_tool_version(proc.fake({"hua --version": "unknown"}), "hua --version").is_fail
>> parse_tool_version(proc.fake({Text: Text}()), "missing").is_fail
rule parse_tool_version(runner proc.Runner, cmd Text) Text fails Text
    res = runner.run_shell(cmd)?
    if not res.ok
        return Fail(f"exit {res.code}")
    end
    found = regex.find("\\d+\\.\\d+\\.\\d+", res.stdout).or_err("bad pattern")?
    v = found.ok_or("no version found")?
    Pass(v)
end"""),

    ("proc-git-status",
     "Write `changed_files(runner proc.Runner) [Text] fails Text` running `git status --short` via `proc.Runner` and parsing modified file paths using `regex`.",
     r"""use proc
use regex

>> changed_files(proc.fake({"git status --short": " M src/main.hua\n?? docs/FM.md\n"})) == Pass(["src/main.hua", "docs/FM.md"])
>> changed_files(proc.fake({"git status --short": ""})) == Pass([Text]())
rule changed_files(runner proc.Runner) [Text] fails Text
    res = runner.run_shell("git status --short")?
    if not res.ok
        return Fail(f"git failed with code {res.code}")
    end
    files = [Text]()
    each ln from res.stdout.lines
        t = ln.trim
        if t != ""
            cleaned = regex.replace("^[A-Z?]+\\s+", t, "").or_err("bad pattern")?
            files.add(cleaned)
        end
    end
    Pass(files)
end"""),

    ("proc-batch-runner",
     "Write `run_checks(runner proc.Runner, cmds [Text]) Int` returning how many commands succeeded (`r.ok`), tested with `proc.fake`.",
     r"""use proc

>> run_checks(proc.fake({"c1": "ok", "c2": "done"}), ["c1", "missing", "c2"]) == 2
rule run_checks(runner proc.Runner, cmds [Text]) Int
    passed = 0
    each c from cmds
        res = runner.run_shell(c)
        when res
            Pass(r) =>
                if r.ok
                    passed += 1
                end
            Fail(_) => _ = 0
        end
    end
    passed
end"""),

    ("sys-env-config",
     "Write `load_config(sys)` and `resolve_port(raw Text?, fallback Int) Int` showing `sys.env(name)` (`Text?`), `.or(...)`, and integer validation.",
     r"""data AppConfig
    host Text
    port Int
    debug Bool
end

>> resolve_port(Hold("9090"), 8080) == 9090
>> resolve_port(Hold("abc"), 8080) == 8080
>> resolve_port(Absent, 8080) == 8080
rule resolve_port(raw Text?, fallback Int) Int
    txt = raw.or("")
    Int(txt).or(fallback)
end

>> build_config(Hold("0.0.0.0"), Hold("7000"), Hold("true")) == AppConfig("0.0.0.0", 7000, true)
>> build_config(Absent, Absent, Absent) == AppConfig("127.0.0.1", 8080, false)
rule build_config(h Text?, p Text?, d Text?) AppConfig
    host = h.or("127.0.0.1")
    port = resolve_port(p, 8080)
    dbg = d.or("false").lower == "true"
    AppConfig(host, port, dbg)
end

rule main(sys)
    cfg = build_config(sys.env("HUA_HOST"), sys.env("HUA_PORT"), sys.env("HUA_DEBUG"))
    sys.print(f"{cfg.host}:{cfg.port} debug={cfg.debug}")
end"""),

    ("option-list-map",
     "Write `non_empty_tags(tags [Text]) [Text]?` and `lookup_scores(scores {Text: Int}?, key Text) Int` demonstrating `[T]?` and `{K: V}?` optional collection types.",
     r""">> non_empty_tags(["  Go ", "", "Hua "]) == Hold(["go", "hua"])
>> non_empty_tags([" ", ""]) == Absent
rule non_empty_tags(tags [Text]) [Text]?
    out = [Text]()
    each t from tags
        c = t.trim.lower
        if c != ""
            out.add(c)
        end
    end
    if out.is_empty
        return Absent
    end
    Hold(out)
end

>> lookup_scores(Hold({"alice": 95}), "alice") == 95
>> lookup_scores(Hold({"alice": 95}), "bob") == 0
>> lookup_scores(Absent, "alice") == 0
rule lookup_scores(scores {Text: Int}?, key Text) Int
    when scores
        Hold(m) => m.get(key).or(0)
        Absent => 0
    end
end"""),

    ("record-field-names",
     "Write `summarize_doc(d TextRecord) Text` on a `data TextRecord` whose fields intentionally share names with built-in helpers (`words`, `lines`, `first`, `last`, `len`, `trim`).",
     r"""data TextRecord
    words [Text]
    lines [Text]
    first Text
    last Text
    len Int
    trim Bool
end

>> summarize_doc(TextRecord(["a", "b"], ["L1"], "a", "b", 2, true)) == "2:a..b(trim=true)/2/1"
rule summarize_doc(d TextRecord) Text
    ws = d.words
    ls = d.lines
    f"{d.len}:{d.first}..{d.last}(trim={d.trim})/{ws.len}/{ls.len}"
end

>> build_doc(" hello world ") == TextRecord(["hello", "world"], [" hello world "], "hello", "world", 2, true)
rule build_doc(raw Text) TextRecord
    w = raw.trim.words
    ls = raw.lines
    fst = w.first.or("")
    lst = w.last.or("")
    TextRecord(w, ls, fst, lst, w.len, raw != raw.trim)
end"""),

    ("http-request-headers",
     "Write `fetch_auth_json(client http.Client, url Text, token Text) Text fails Text` using `http.Client.request` with custom headers and `regex` token validation.",
     r"""use http
use regex

>> fetch_auth_json(http.fake({"https://api.test/me": "{\"ok\":true}"}), "https://api.test/me", "tok_valid123") == Pass("{\"ok\":true}")
>> fetch_auth_json(http.fake({"https://api.test/me": "ok"}), "https://api.test/me", "bad").is_fail
rule fetch_auth_json(client http.Client, url Text, token Text) Text fails Text
    shaped = regex.matches("^tok_[A-Za-z0-9]{6,}$", token).or_err("bad pattern")?
    if not shaped
        return Fail("invalid api token format")
    end
    hdrs = {"Authorization": f"Bearer {token}", "Accept": "application/json"}
    res = client.request("GET", url, "", hdrs)?
    if not res.ok
        return Fail(f"http error {res.status}")
    end
    Pass(res.body)
end"""),

    ("regex-phone-normalize",
     "Write `normalize_phone(raw Text) Text fails Text` using `regex` to strip formatting and normalize 10-digit US numbers to `(XXX) XXX-XXXX`.",
     r"""use regex

>> normalize_phone("1-800-555-0199").is_fail
>> normalize_phone("(415) 555-0142") == Pass("(415) 555-0142")
>> normalize_phone("415.555.0142") == Pass("(415) 555-0142")
rule normalize_phone(raw Text) Text fails Text
    digits = regex.replace("[^0-9]", raw, "").or_err("bad pattern")?
    ten = regex.matches("^\\d{10}$", digits).or_err("bad pattern")?
    if not ten
        return Fail(f"expected 10 digits, got: {raw}")
    end
    a = digits[0..3]
    b = digits[3..6]
    c = digits[6..10]
    Pass(f"({a}) {b}-{c}")
end"""),

    ("proc-http-deploy-check",
     "Write `smoke_check(runner proc.Runner, client http.Client, cmd Text, url Text) Text fails Text` combining `proc.Runner` and `http.Client`.",
     r"""use proc
use http
use regex

>> smoke_check(proc.fake({"ping": "ready 10ms"}), http.fake({"https://app.test/ok": "healthy"}), "ping", "https://app.test/ok") == Pass("ready|healthy")
>> smoke_check(proc.fake({"ping": "down"}), http.fake({"https://app.test/ok": "healthy"}), "ping", "https://app.test/ok").is_fail
rule smoke_check(runner proc.Runner, client http.Client, cmd Text, url Text) Text fails Text
    pr = runner.run_shell(cmd)?
    ready = regex.matches("ready", pr.stdout).or_err("bad pattern")?
    if not pr.ok or not ready
        return Fail("service process not ready")
    end
    hr = client.get(url)?
    if not hr.ok
        return Fail(f"http {hr.status}")
    end
    Pass(f"ready|{hr.body.trim}")
end"""),
]

# Real broken -> verified fixed multi-turn repair pairs (validated against live hua.exe + cl.exe)
REPAIRS = [
    ("repair-regex-escape",
     "Write `extract_digits(s Text) [Text]` using `regex.find_all`.",
     r"""use regex

>> extract_digits("a1 b22") == ["1", "22"]
rule extract_digits(s Text) [Text]
    regex.find_all("\d+", s)
end""",
     r"""use regex

>> extract_digits("a1 b22") == ["1", "22"]
>> extract_digits("none") == [Text]()
rule extract_digits(s Text) [Text]
    regex.find_all("\\d+", s).or([Text]())
end"""),

    ("repair-regex-find-opt",
     "Write `first_word(s Text) Text` using `regex.find` returning `\"\"` when absent.",
     r"""use regex

>> first_word("123 hello world") == "hello"
>> first_word("123") == ""
rule first_word(s Text) Text
    regex.find("[A-Za-z]+", s)
end""",
     r"""use regex

>> first_word("123 hello world") == "hello"
>> first_word("123") == ""
rule first_word(s Text) Text
    regex.find("[A-Za-z]+", s).or(Absent).or("")
end"""),

    ("repair-http-unwrap",
     "Write `fetch_body(client http.Client, url Text) Text fails Text` using `http.fake` tests.",
     r"""use http

>> fetch_body(http.fake({"https://x.test": "hi"}), "https://x.test") == Pass("hi")
rule fetch_body(client http.Client, url Text) Text fails Text
    r = client.get(url)
    Pass(r.body)
end""",
     r"""use http

>> fetch_body(http.fake({"https://x.test": "hi"}), "https://x.test") == Pass("hi")
>> fetch_body(http.fake({Text: Text}()), "https://x.test/miss").is_fail
rule fetch_body(client http.Client, url Text) Text fails Text
    r = client.get(url)?
    if not r.ok
        return Fail(f"HTTP {r.status}")
    end
    Pass(r.body)
end"""),

    ("repair-short-test-is-fail",
     "Write `parse_pos_num(s Text) Int fails Text` using `regex.matches` and `Int(s)`.",
     r"""use regex

>> parse_pos_num("42") == Pass(42)
>> ("bad").is_fail
rule parse_pos_num(s Text) Int fails Text
    digits = regex.matches("^\\d+$", s).or_err("bad pattern")?
    if not digits
        return Fail("not digits")
    end
    Int(s).ok_or("bad int")
end""",
     r"""use regex

>> parse_pos_num("42") == Pass(42)
>> parse_pos_num("bad").is_fail
rule parse_pos_num(s Text) Int fails Text
    digits = regex.matches("^\\d+$", s).or_err("bad pattern")?
    if not digits
        return Fail("not digits")
    end
    n = Int(s).ok_or("bad int")?
    Pass(n)
end"""),

    ("repair-proc-fake-check",
     "Write `run_echo(runner proc.Runner, cmd Text) Text fails Text` using `proc`.",
     r"""use proc

>> run_echo(proc.fake({"hi": "world"}), "hi") == Pass("world")
rule run_echo(runner proc.Runner, cmd Text) Text fails Text
    out = runner.run_shell(cmd)
    Pass(out.stdout)
end""",
     r"""use proc

>> run_echo(proc.fake({"hi": "world"}), "hi") == Pass("world")
>> run_echo(proc.fake({Text: Text}()), "missing").is_fail
rule run_echo(runner proc.Runner, cmd Text) Text fails Text
    res = runner.run_shell(cmd)?
    if not res.ok
        return Fail(f"exit {res.code}")
    end
    Pass(res.stdout)
end"""),

    ("repair-opt-list-syntax",
     "Write `filter_nums(xs [Int]) [Int]?` returning `Absent` when no positive numbers exist.",
     r"""data Box
    vals [Int]?
end

>> filter_nums([-1, 0]) == Absent
>> filter_nums([2, -1, 5]) == Hold([2, 5])
rule filter_nums(xs [Int]) [Int]?
    out = [Int]()
    each x from xs
        if x > 0
            out.add(x)
        end
    end
    out
end""",
     r"""data Box
    vals [Int]?
end

>> filter_nums([-1, 0]) == Absent
>> filter_nums([2, -1, 5]) == Hold([2, 5])
rule filter_nums(xs [Int]) [Int]?
    out = [Int]()
    each x from xs
        if x > 0
            out.add(x)
        end
    end
    if out.is_empty
        return Absent
    end
    Hold(out)
end"""),
]


def main():
    sections = load_fm_sections()
    rows = []
    with tempfile.TemporaryDirectory() as tmp:
        for idx, (rid, desc, code) in enumerate(PROGRAMS):
            st, msg = run_hua_test(code, tmp, f"pos_{idx}")
            if st != "PASS":
                raise RuntimeError(f"{rid} failed ({st}): {msg}")
            sys_p = build_system_prompt(sections, code)
            usr_p = make_user_prompt(desc, code)
            rows.append({
                "id": rid,
                "messages": [
                    {"role": "system", "content": sys_p},
                    {"role": "user", "content": usr_p},
                    {"role": "assistant", "content": f"```hua\n{code.strip()}\n```"},
                ],
            })

        for idx, (rid, desc, bad_code, good_code) in enumerate(REPAIRS):
            st_bad, err_msg = run_hua_test(bad_code, tmp, f"bad_{idx}")
            if st_bad == "PASS":
                raise RuntimeError(f"Repair {rid} bad_code unexpectedly passed!")
            st_good, good_msg = run_hua_test(good_code, tmp, f"good_{idx}")
            if st_good != "PASS":
                raise RuntimeError(f"Repair {rid} good_code failed ({st_good}): {good_msg}")
            sys_p = build_system_prompt(sections, good_code)
            usr_p = make_user_prompt(desc, good_code)
            fb = (f"Your Hooah code failed self-check ({st_bad}):\n{err_msg}\n\n"
                  "Fix the code carefully and reply with one complete ```hua fenced block and nothing else.")
            rows.append({
                "id": rid,
                "messages": [
                    {"role": "system", "content": sys_p},
                    {"role": "user", "content": usr_p},
                    {"role": "assistant", "content": f"```hua\n{bad_code.strip()}\n```"},
                    {"role": "user", "content": fb},
                    {"role": "assistant", "content": f"```hua\n{good_code.strip()}\n```"},
                ],
            })

    with open(OUT_CAP_ONLY, "w", encoding="utf-8", newline="\n") as f:
        for r in rows:
            f.write(json.dumps(r, ensure_ascii=False) + "\n")

    base_rows = [json.loads(l) for l in open(BASE_ROWS, encoding="utf-8") if l.strip()]
    merged = base_rows + rows
    with open(OUT_V4, "w", encoding="utf-8", newline="\n") as f:
        for r in merged:
            f.write(json.dumps(r, ensure_ascii=False) + "\n")

    print(f"VERIFIED capability rows: {len(PROGRAMS)} single-turn + {len(REPAIRS)} repairs = {len(rows)}")
    print(f"MERGED {len(base_rows)} + {len(rows)} = {len(merged)} rows -> {OUT_V4}")


if __name__ == "__main__":
    main()
