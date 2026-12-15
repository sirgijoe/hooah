#!/usr/bin/env python3
"""Program generator for the H3 typed-vs-boxed fuzz checks (tools/proof/fuzz_typed.sh, tools/proof/nine_build.sh).
Usage: python3 -I tools/proof/gen_typed.py OUTDIR COUNT [SEED0]   writes OUTDIR/p<seed>.hua for seeds SEED0 .. SEED0+COUNT-1 (default SEED0 1).
Every program is a function of its seed. A program has 3 to 8 rule entries. Each entry is one of these templates (S6 hardening):
  plain   scalar parameters (Int, Float, Bool) and a `[Int]` parameter, locals, `if`/`while`/`each`, calls to earlier rules (direct typed calls)
  rec     self-recursion with a bounded counter (raw parameters and result, depth at most 9)
  wide    a Float local first set from an Int, then from a Float (`_wide_names`)
  branch  one name typed differently in the two branches of an `if` (Int in one, Bool in the other)
  list    rules handed to map, keep, any and sorted (helpers of one Int parameter), over a `[Int]` parameter
  fails   `Int|Float|Bool fails Text` with `Fail` and `Pass`, read by `.or(d)` from a plain rule
  flow    (S7) `each` over `[Int]`, `[Float]` and `[Bool]` lists, `.or(d)` and a `when` on a `fails Text` result with binders
  tryr    (S7) a `fails Text` rule that reads other `fails` rules with `?` and `.or`
  nfails  (S8) `Nothing fails Text` (no value), read by `?` as a statement inside `tryr` rules and printed by `main`
  opt     (S7) an `Int?` producer, an `Int?` rule that reads it with `?`, and `when` / `.or` on it
  shape   (S7) a choice with Int, Float and Bool payloads built from scalars and read by `when` with binders
  S9 additions: cross-module calls (`use mxSEED`, a second file mxSEED.hua with two plain rules that call each other; main calls them as `mxSEED.rN`),
  raw compound assignments (`+= -= *=` on Int, `+= -= *= /=` on Float, right sides that overflow or divide by zero), `Nothing fails Text`
  rules ending in `Pass(Nothing)` and read by `when` (in main and inside `tryr`), and `and`/`or` whose right side faults or holds `?` or `.or`.
Options: `--fails-weight N` (or env GEN_FAILS_WEIGHT) makes the `fails` and `tryr` templates N times as likely (default 1), for the S8 runs.
`main` prints each result. Constants come from the edges (MAX, MIN, 3037000500, 2^53 +- 1, 0.1, 1e308).
Constant-only Int arithmetic is kept small, so the checker never rejects a program for a constant that does not fit (FM: constant expressions).
Mixed Int/Float operators take small Int literals (exact as a Float).
Order rule (H3-DESIGN.md section 7): two operands of one operator are not both able to fault with different messages, and a call is never beside an operand that can fault.
"""
import random, sys, os

INTS = ["0", "1", "-1", "2", "3", "7", "-5", "100", "255", "9223372036854775807", "(-9223372036854775807 - 1)",
        "9223372036854775806", "3037000500", "9007199254740991", "9007199254740993", "-3037000500"]
SMALL = ["0", "1", "-1", "2", "3", "7", "-5", "100", "255"]
NZ = ["1", "2", "3", "7", "-5", "100", "255"]
FLTS = ["0.0", "1.0", "-1.5", "0.1", "2.5", "100.0", "0.30000000000000004", "-0.0", "1" + "0" * 308 + ".0", "123456789.125"]
SMALLF = ["0.0", "1.0", "-1.5", "0.1", "2.5", "100.0"]
NZF = ["1.0", "-1.5", "0.1", "2.5", "100.0"]
FAULT_SHARE_NOTE = "about 30% of programs end in a fault"


SHAPE_DECL = """choice Sh
    Dot(n Int)
    Disc(r Float, solid Bool)
    Pair(a Int, b Int)
    Tag(label Text, size Int)
end
"""


def r_choice_nonzero(r):
    return r.random() < 0.7


class E:
    def __init__(self, code, ty, faults=(), call=False, const=False):
        self.code, self.ty, self.faults, self.call, self.const = code, ty, frozenset(faults), call, const

    @property
    def risky(self):
        return bool(self.faults) or self.call


def compatible(a, b):
    if a.risky and b.risky:
        if a.call or b.call:
            return False
        return len(a.faults | b.faults) <= 1
    return True


class Gen:
    def __init__(self, rnd):
        self.r = rnd

    def lit(self, ty, small=False, nonzero=False):
        r = self.r
        if ty == "Int":
            pool = NZ if nonzero else (SMALL if (small or r.random() < 0.9) else INTS)
            return E(r.choice(pool), "Int", const=True)
        if ty == "Float":
            if nonzero:
                pool = NZF
            else:
                pool = SMALLF if (small or r.random() < 0.7) else FLTS
            return E(r.choice(pool), "Float", const=True)
        return E(r.choice(["true", "false"]), "Bool", const=True)

    def fix(self, e, ty, nonzero=False):
        """A constant operand is replaced by a small literal: constant Int arithmetic must not overflow at check time."""
        if e.const:
            return self.lit(ty, small=True, nonzero=nonzero)
        return e

    def leaf(self, ty, env, small=False):
        r = self.r
        cands = [n for n, t in env if t == ty]
        if ty == "Int":
            cands += [f"{n}.len" for n, t in env if t == "[Int]"]
            cands += [f"{n}[{r.randint(0, 2)}]" for n, t in env if t == "[Int]"]
        if cands and r.random() < 0.65:
            return E(r.choice(cands), ty)
        return self.lit(ty, small)

    def pair(self, ty_l, ty_r, env, d, calls, small=False, nonzero_r=False):
        mixed = {ty_l, ty_r} == {"Int", "Float"}
        if mixed:
            small = True   # an Int literal beside a Float must be exact as a Float
        l = self.expr(ty_l, env, d - 1, calls, small)
        rr = self.expr(ty_r, env, d - 1, calls, small)
        if not compatible(l, rr):
            rr = self.leaf(ty_r, env, small)
        if l.const and rr.const:
            l = self.lit(ty_l, small=True)
            rr = self.lit(ty_r, small=True, nonzero=nonzero_r)
        elif nonzero_r and (rr.const or r_choice_nonzero(self.r)):
            rr = self.lit(ty_r, small=True, nonzero=True)   # most divisors are non-zero literals: faults stay near 30%
        return l, rr

    def expr(self, ty, env, d, calls, small=False):
        r = self.r
        if d <= 0 or r.random() < 0.2:
            return self.leaf(ty, env, small)
        if ty == "Int":
            k = r.choice(["+", "-", "*", "div", "%", "neg", "floor", "call", "if0", "bits"])
            if k in ("+", "-", "*"):
                l, rr = self.pair("Int", "Int", env, d, calls, small)
                return E(f"({l.code} {k} {rr.code})", "Int", l.faults | rr.faults | {"ovf"}, l.call or rr.call, l.const and rr.const)
            if k in ("div", "%"):
                l, rr = self.pair("Int", "Int", env, d, calls, small, nonzero_r=True)
                cls = "idiv" if k == "div" else "irem"
                return E(f"({l.code} {k} {rr.code})", "Int", l.faults | rr.faults | {cls, "ovf"}, l.call or rr.call, l.const and rr.const)
            if k == "neg":
                x0 = self.expr("Int", env, d - 1, calls, small)
                x = self.fix(x0, "Int")
                return E(f"(-({x.code}))", "Int", x.faults | {"ovf"}, x.call, x0.const)
            if k == "floor":
                x0 = self.expr("Float", env, d - 1, calls, True)
                x = self.fix(x0, "Float")
                return E(f"({x.code}).floor", "Int", x.faults | {"ovf"}, x.call, x0.const)
            if k == "bits":   # the bits module: never faults except a shift count outside 0..63 (rare literal); an ordinary call for operand order
                op = r.choice(["and", "or", "xor", "not", "shl", "shr"])
                if op in ("and", "or", "xor"):
                    l, rr = self.pair("Int", "Int", env, d, calls, small)
                    return E(f"bits.{op}({l.code}, {rr.code})", "Int", l.faults | rr.faults, True)
                x0 = self.expr("Int", env, d - 1, calls, small)
                x = self.fix(x0, "Int")
                if op == "not":
                    return E(f"bits.not({x.code})", "Int", x.faults, True)
                n = r.choice(["0", "1", "5", "31", "32", "62", "63"]) if r.random() < 0.96 else r.choice(["64", "-1"])
                return E(f"bits.{op}({x.code}, {n})", "Int", x.faults | ({"bsh"} if n in ("64", "-1") else set()), True)
            if k == "call" and calls:
                return self.call("Int", env, d, calls) or self.leaf(ty, env, small)
            return self.leaf(ty, env, small)
        if ty == "Float":
            k = r.choice(["+", "-", "*", "/", "neg", "mix", "float", "call"])
            if k in ("+", "-", "*"):
                l, rr = self.pair("Float", "Float", env, d, calls, True)
                return E(f"({l.code} {k} {rr.code})", "Float", l.faults | rr.faults | {"fl"}, l.call or rr.call, l.const and rr.const)
            if k == "/":
                tl, tr = r.choice(["Float", "Int"]), r.choice(["Float", "Int"])
                l, rr = self.pair(tl, tr, env, d, calls, True)
                return E(f"({l.code} / {rr.code})", "Float", l.faults | rr.faults | {"fl", "fdiv"}, l.call or rr.call, l.const and rr.const)
            if k == "neg":
                x0 = self.expr("Float", env, d - 1, calls, small)
                x = self.fix(x0, "Float")
                return E(f"(-({x.code}))", "Float", x.faults | {"fl"}, x.call, x0.const)
            if k == "mix":
                l, rr = self.pair("Int", "Float", env, d, calls, True)
                op = r.choice(["+", "-", "*"])
                return E(f"({l.code} {op} {rr.code})", "Float", l.faults | rr.faults | {"fl", "ovf"}, l.call or rr.call, l.const and rr.const)
            if k == "float":
                x0 = self.expr("Int", env, d - 1, calls, True)
                x = self.fix(x0, "Int")
                return E(f"Float({x.code})", "Float", x.faults, x.call, x0.const)
            if k == "call" and calls:
                return self.call("Float", env, d, calls) or self.leaf(ty, env, small)
            return self.leaf(ty, env, small)
        # Bool
        k = r.choice(["cmpi", "cmpf", "cmpm", "not", "and", "or", "eqb", "empty", "call"])
        if k == "cmpi":
            l, rr = self.pair("Int", "Int", env, d, calls, small)
            op = r.choice(["<", "<=", ">", ">=", "==", "!="])
            return E(f"({l.code} {op} {rr.code})", "Bool", l.faults | rr.faults, l.call or rr.call, l.const and rr.const)
        if k == "cmpf":
            l, rr = self.pair("Float", "Float", env, d, calls, True)
            op = r.choice(["<", "<=", ">", ">=", "==", "!="])
            return E(f"({l.code} {op} {rr.code})", "Bool", l.faults | rr.faults, l.call or rr.call, l.const and rr.const)
        if k == "cmpm":
            l, rr = self.pair("Int", "Float", env, d, calls, True)
            op = r.choice(["<", "<=", ">", ">=", "==", "!="])
            return E(f"({l.code} {op} {rr.code})", "Bool", l.faults | rr.faults, l.call or rr.call, l.const and rr.const)
        if k == "not":
            x = self.expr("Bool", env, d - 1, calls, small)
            return E(f"(not {x.code})", "Bool", x.faults, x.call, x.const)
        if k in ("and", "or"):   # left to right in both modes; the right side runs only when needed
            l = self.expr("Bool", env, d - 1, calls, small)
            rr = self.expr("Bool", env, d - 1, calls, small)
            if l.call and rr.call:
                rr = self.leaf("Bool", env)
            return E(f"({l.code} {k} {rr.code})", "Bool", l.faults | rr.faults, l.call or rr.call, l.const and rr.const)
        if k == "eqb":
            l, rr = self.pair("Bool", "Bool", env, d, calls, small)
            return E(f"({l.code} {r.choice(['==', '!='])} {rr.code})", "Bool", l.faults | rr.faults, l.call or rr.call, l.const and rr.const)
        if k == "empty":
            ls = [n for n, t in env if t == "[Int]"]
            if ls:
                return E(f"{r.choice(ls)}.is_empty", "Bool")
            return self.leaf("Bool", env)
        if k == "call" and calls:
            return self.call("Bool", env, d, calls) or self.leaf(ty, env)
        return self.leaf(ty, env)

    def call(self, ty, env, d, calls):
        cands = [c for c in calls if c[2] == ty]
        if not cands:
            return None
        name, params, _ = self.r.choice(cands)
        args = []
        for pn, pt in params:
            if pt == "[Int]":
                ls = [n for n, t in env if t == "[Int]"]
                args.append(self.r.choice(ls) if ls else "[1, 2, 3, 4]")
            else:
                args.append(self.leaf(pt, env, True).code)   # leaves only: a call never sits beside an operand that can fault
        return E(f"{name}({', '.join(args)})", ty, {"ovf", "idiv", "irem", "fl", "fdiv"}, True)


def scalar_params(r, k):
    return [(f"p{j}", r.choice(["Int", "Int", "Float", "Bool"])) for j in range(k)]


def compound_stmt(g, locs, env, calls, ind):
    """S9: a raw compound assignment on an Int or Float local. The right side can overflow (Int) or divide by zero (Float), so the rule may fault."""
    r = g.r
    cands = [(n, t) for n, t in locs if t in ("Int", "Float")]
    if not cands:
        return None
    n, t = r.choice(cands)
    if t == "Int":
        op = r.choice(["+=", "-=", "*="])
        rhs = r.choice(["9223372036854775807", "3037000500", "(-1)", "2"]) if r.random() < 0.3 else g.expr("Int", env, 2, calls).code
    else:
        op = r.choice(["+=", "-=", "*=", "/="])
        if op == "/=":
            rhs = r.choice(["0.0", "0.0", "2.5"]) if r.random() < 0.3 else r.choice(NZF)
        else:
            rhs = g.expr("Float", env, 2, calls).code
    return f"{ind}{n} {op} {rhs}"


def short_circuit(g, env, ints_f):
    """S9: `and` / `or` in a fails rule, read as an `if` condition. The right side faults (integer division by a variable),
    or holds `?` on a fails call, or a `.or(d)`. Left side is a leaf, so the pair is never two risky operands."""
    r = g.r
    op = r.choice(["and", "or"])
    left = g.leaf("Bool", env)
    ivs = [n for n, t in env if t == "Int"]
    k = r.choice(["try", "or", "fault"]) if ints_f else "fault"
    if k == "fault" and not ivs:
        k = "try" if ints_f else None
    if k == "try":
        fname, fparams, _ = r.choice(ints_f)
        right = f"({fname}({fail_args(g, fparams)})? > {r.choice(SMALL)})"
    elif k == "or":
        fname, fparams, _ = r.choice(ints_f)
        right = f"({fname}({fail_args(g, fparams)}).or({r.choice(SMALL)}) > {r.choice(SMALL)})"
    elif k == "fault":
        right = f"({r.choice(ivs)} div {r.choice(ivs)} > 0)"
    else:
        right = g.leaf("Bool", env).code
    return f"{left.code} {op} {right}"


def gen_plain(g, idx, calls, fcalls):
    r = g.r
    name = f"r{idx}"
    params = [(f"p{k}", r.choice(["Int", "Int", "Float", "Bool", "[Int]"])) for k in range(r.randint(1, 3))]
    ret = r.choice(["Int", "Int", "Float", "Bool"])
    env = list(params)
    lines = []
    ind = "    "
    if fcalls and r.random() < 0.4:   # a `fails Text` result read with .or(d): a raw Int local
        fname, fparams, fret = r.choice(fcalls)
        args = [g.lit(pt, True).code if pt != "[Int]" else "[1, 2, 3]" for _, pt in fparams]
        dflt = g.lit(fret, True).code
        if fret == "Float" and r.random() < 0.3:
            dflt = r.choice(NZ)   # an Int default into a Float result is widened
        lines.append(f"{ind}fv = {fname}({', '.join(args)}).or({dflt})")
        env.append(("fv", fret))
    nloc = r.randint(0, 3)
    locs = []
    for k in range(nloc):
        t = r.choice(["Int", "Float", "Bool"])
        e = g.expr(t, env, 2, calls)
        lines.append(f"{ind}v{k} = {e.code}")
        env.append((f"v{k}", t)); locs.append((f"v{k}", t))
    if locs:   # S9: raw compound assignments on the locals
        for _ in range(r.randint(0, 2)):
            line = compound_stmt(g, locs, env, calls, ind)
            if line:
                lines.append(line)
    nblocks = r.randint(0, 2)
    for b in range(nblocks):
        kind = r.choice(["if", "while", "each", "ifret"])
        if kind in ("if", "ifret"):
            c = g.expr("Bool", env, 2, calls)
            lines.append(f"{ind}if {c.code}")
            if kind == "ifret":
                lines.append(f"{ind}    return {g.expr(ret, env, 2, calls).code}")
            elif locs:
                n, t = r.choice(locs)
                lines.append(f"{ind}    {n} = {g.expr(t, env, 2, calls).code}")
            else:
                lines.append(f"{ind}    _ = 0")
            if r.random() < 0.5 and locs:
                n, t = r.choice(locs)
                lines.append(f"{ind}else")
                lines.append(f"{ind}    {n} = {g.expr(t, env, 2, calls).code}")
            lines.append(f"{ind}end")
        elif kind == "while":
            iv = f"i{b}"
            lines.append(f"{ind}{iv} = 0")
            lines.append(f"{ind}while {iv} < {r.randint(1, 20)} and {g.expr('Bool', env, 1, None).code}")
            if locs:
                n, t = r.choice(locs)
                lines.append(f"{ind}    {n} = {g.expr(t, env, 2, calls).code}")
            lines.append(f"{ind}    {iv} = {iv} + 1")
            lines.append(f"{ind}end")
        else:
            iv = f"j{b}"
            lines.append(f"{ind}each {iv} from 0..{r.randint(1, 20)}")
            if locs:
                n, t = r.choice(locs)
                lines.append(f"{ind}    {n} = {g.expr(t, env, 2, calls).code}")
            else:
                lines.append(f"{ind}    _ = 0")
            lines.append(f"{ind}end")
    lines.append(f"{ind}{g.expr(ret, env, 3, calls).code}")
    decl = ", ".join(f"{n} {t}" for n, t in params)
    return (name, params, ret), f"rule {name}({decl}) {ret}\n" + "\n".join(lines) + "\nend\n", []


def gen_rec(g, idx, calls):
    """Self-recursion: the counter n is guarded, so the depth is at most `bound`; the arguments of the recursive call are leaves."""
    r = g.r
    name = f"r{idx}"
    ret = r.choice(["Int", "Float"])
    params = [("n", "Int"), ("acc", ret)]
    env = list(params)
    bound = r.randint(2, 9)
    lines = [f"    if n <= 0 or n > {bound}", f"        return {g.expr(ret, env, 2, None).code}", "    end",
             "    k = n - 1", f"    s = {g.expr(ret, env + [('k', 'Int')], 2, None).code}", f"    {name}(k, s)"]
    return (name, params, ret), f"rule {name}(n Int, acc {ret}) {ret}\n" + "\n".join(lines) + "\nend\n", []


def gen_wide(g, idx, calls):
    """A Float local set from an Int, then from a Float: the name is wide (Int first, Float later)."""
    r = g.r
    name = f"w{idx}"
    params = scalar_params(r, r.randint(1, 2))
    env = list(params)
    lines = [f"    w = {g.expr('Int', env, 2, None).code}",
             f"    w = {g.expr('Float', env, 2, None).code}"]
    tail = g.expr("Float", env, 2, None)
    lines.append(f"    (w + {tail.code})")
    decl = ", ".join(f"{n} {t}" for n, t in params)
    return (name, params, "Float"), f"rule {name}({decl}) Float\n" + "\n".join(lines) + "\nend\n", []


def gen_branch(g, idx, calls):
    """One name, `t`, is Int in the then-branch and Bool in the else-branch; neither is in scope after the `if`."""
    r = g.r
    name = f"b{idx}"
    params = [(f"p{k}", r.choice(["Int", "Bool"])) for k in range(r.randint(1, 2))]
    env = list(params)
    lines = ["    res = 0",
             f"    if {g.expr('Bool', env, 2, None).code}",
             f"        t = {g.expr('Int', env, 2, None).code}",
             f"        res = {g.expr('Int', env + [('t', 'Int')], 1, None).code}",
             "    else",
             f"        t = {g.expr('Bool', env, 2, None).code}",
             "        if t",
             "            res = 7",
             "        end",
             "    end",
             "    res"]
    decl = ", ".join(f"{n} {t}" for n, t in params)
    return (name, params, "Int"), f"rule {name}({decl}) Int\n" + "\n".join(lines) + "\nend\n", []


def gen_fails(g, idx, calls):
    r = g.r
    name = f"f{idx}"
    params = scalar_params(r, r.randint(1, 2))
    env = list(params)
    ret = r.choice(["Int", "Int", "Float", "Bool"])
    lines = [f"    if {g.expr('Bool', env, 1, None).code}",
             f'        return Fail("bad {idx}")', "    end",
             f"    Pass({g.expr(ret, env, 3, calls if ret == 'Int' else None).code})"]
    decl = ", ".join(f"{n} {t}" for n, t in params)
    return (name, params, ret), f"rule {name}({decl}) {ret} fails Text\n" + "\n".join(lines) + "\nend\n", []


def fail_args(g, params):
    return ", ".join(g.lit(pt, True).code for _, pt in params)


def gen_flow(g, idx, calls, fcalls):
    """S7: `each` over scalar lists (raw items), `.or(d)` with a raw default, a final `when` with binders on a `fails Text` result."""
    r = g.r
    name = f"fl{idx}"
    params = [("xs", "[Int]")] + [(f"p{k}", r.choice(["Int", "Int", "Float", "Bool"])) for k in range(r.randint(1, 2))]
    env = list(params)
    ind = "    "
    lines = [f"{ind}acc = 0", f"{ind}each x from xs",
             f"{ind}    acc = {g.expr('Int', env + [('x', 'Int'), ('acc', 'Int')], 2, None).code}", f"{ind}end"]
    env.append(("acc", "Int"))
    items = ", ".join(r.choice(SMALLF) for _ in range(r.randint(2, 4)))
    lines += [f"{ind}fs = [{items}]", f"{ind}ft = 0.0", f"{ind}each f from fs",
              f"{ind}    ft = {g.expr('Float', env + [('f', 'Float'), ('ft', 'Float')], 2, None).code}", f"{ind}end"]
    env.append(("ft", "Float"))
    bits = ", ".join(r.choice(["true", "false"]) for _ in range(r.randint(2, 4)))
    lines += [f"{ind}bs = [{bits}]", f"{ind}bn = 0", f"{ind}each b from bs", f"{ind}    if b and {g.expr('Bool', env, 1, None).code}",
              f"{ind}        bn = bn + {r.choice(NZ)}", f"{ind}    end", f"{ind}end"]
    env.append(("bn", "Int"))
    ints = [c for c in fcalls if c[2] == "Int"]
    if ints and r.random() < 0.7:
        fname, fparams, _ = r.choice(ints)
        lines.append(f"{ind}q = {fname}({fail_args(g, fparams)}).or({g.expr('Int', env, 2, None).code})")
        env.append(("q", "Int"))
    fl = [c for c in fcalls if c[2] == "Float"]
    if fl and r.random() < 0.5:
        fname, fparams, _ = r.choice(fl)
        lines.append(f"{ind}qf = {fname}({fail_args(g, fparams)}).or({g.expr('Float', env, 1, None).code})")
        env.append(("qf", "Float"))
    if ints and r.random() < 0.7:
        fname, fparams, _ = r.choice(ints)
        pas = g.expr("Int", env + [("v", "Int")], 2, None)
        lines += [f"{ind}when {fname}({fail_args(g, fparams)})",
                  f"{ind}    Pass(v) => {pas.code}",
                  f"{ind}    Fail(m) => {g.expr('Int', env, 1, None).code} + m.len", f"{ind}end"]
    else:
        lines.append(f"{ind}{g.expr('Int', env, 2, None).code}")
    decl = ", ".join(f"{n} {t}" for n, t in params)
    return (name, params, "Int"), f"rule {name}({decl}) Int\n" + "\n".join(lines) + "\nend\n", []


def gen_nfails(g, idx, calls):
    """S8: a `Nothing fails Text` rule: `Fail` on a condition, otherwise falls off the end."""
    r = g.r
    name = f"n{idx}"
    params = scalar_params(r, r.randint(1, 2))
    env = list(params)
    ind = "    "
    lines = [f"{ind}if {g.expr('Bool', env, 1, None).code}", f'{ind}    return Fail("{name}")', f"{ind}end",
             f"{ind}t = {g.expr('Int', env, 2, None).code}", f"{ind}if t > {r.choice(SMALL)}",
             f'{ind}    return Fail(f"big {{t}}")', f"{ind}end"]
    if r.random() < 0.5:   # S9: end with an explicit `Pass(Nothing)` instead of falling off the end
        lines.append(f"{ind}Pass(Nothing)")
    decl = ", ".join(f"{n} {t}" for n, t in params)
    return (name, params, "Nothing"), f"rule {name}({decl}) fails Text\n" + "\n".join(lines) + "\nend\n", []


def gen_tryr(g, idx, calls, fcalls, ncalls=()):
    """S7: a `fails Text` rule that reads other fails rules with `?`, so the value out of `?` is raw (Int, Float or Bool)."""
    r = g.r
    name = f"t{idx}"
    params = scalar_params(r, r.randint(1, 2))
    env = list(params)
    ind = "    "
    lines = []
    k = 0
    for fname, fparams, fret in r.sample(fcalls, min(len(fcalls), 2)):
        v = f"a{k}"
        lines.append(f"{ind}{v} = {fname}({fail_args(g, fparams)})?")
        env.append((v, fret))
        k += 1
    if fcalls and r.random() < 0.5:
        fname, fparams, fret = r.choice(fcalls)
        v = f"d{k}"
        lines.append(f"{ind}{v} = {fname}({fail_args(g, fparams)}).or({g.lit(fret, True).code})")
        env.append((v, fret))
    if fcalls and r.random() < 0.5:   # a default that is itself hoisted: `.or(g(..)?)` or `.or(g(..).or(lit))`
        fa = r.choice(fcalls)
        same = [c for c in fcalls if c[2] == fa[2]]
        fb = r.choice(same)
        v = f"h{k}"
        if r.random() < 0.5:
            dd = f"{fb[0]}({fail_args(g, fb[1])})?"
        else:
            dd = f"{fb[0]}({fail_args(g, fb[1])}).or({g.lit(fa[2], True).code})"
        lines.append(f"{ind}{v} = {fa[0]}({fail_args(g, fa[1])}).or({dd})")
        env.append((v, fa[2]))
    if ncalls and r.random() < 0.6:   # a `Nothing fails Text` call as a statement: `n(..)?`
        nname, nparams, _ = r.choice(ncalls)
        lines.append(f"{ind}{nname}({fail_args(g, nparams)})?")
    if ncalls and r.random() < 0.4:   # S9: the same Nothing result read by `when` (the slow result split), not by `?`
        nname, nparams, _ = r.choice(ncalls)
        lines += [f"{ind}when {nname}({fail_args(g, nparams)})", f"{ind}    Pass(_) => _ = 0",
                  f"{ind}    Fail(m) => _ = m.len", f"{ind}end"]
    if r.random() < 0.6:   # S9: and/or with a right side that faults or holds `?` / `.or`
        ints_f = [c for c in fcalls if c[2] == "Int"]
        sc = short_circuit(g, env, ints_f)
        if sc:
            lines += [f"{ind}if {sc}", f'{ind}    return Fail("sc{idx}")', f"{ind}end"]
    lines += [f"{ind}if {g.expr('Bool', env, 1, None).code}", f'{ind}    return Fail("t{idx}")', f"{ind}end",
              f"{ind}Pass({g.expr('Int', env, 3, None).code})"]
    decl = ", ".join(f"{n} {t}" for n, t in params)
    return (name, params, "Int"), f"rule {name}({decl}) Int fails Text\n" + "\n".join(lines) + "\nend\n", []


def gen_opt(g, idx, calls):
    """S7: an `Int?` producer, a rule that reads it with `?` and `.or`, and a consumer with `when` binders."""
    r = g.r
    p = f"o{idx}"
    q = f"oq{idx}"
    c = f"oc{idx}"
    th = r.choice(SMALL)
    prod = f"rule {p}(xs [Int], k Int) Int?\n    each i from 0..xs.len\n        if xs[i] > k\n            return Hold(i)\n        end\n    end\n    Absent\nend\n"
    env = [("xs", "[Int]"), ("k", "Int"), ("i", "Int")]
    qq = (f"rule {q}(xs [Int], k Int) Int?\n    i = {p}(xs, k)?\n"
          f"    Hold({g.expr('Int', env, 2, None).code})\nend\n")
    env2 = [("xs", "[Int]"), ("k", "Int")]
    d = g.expr("Int", env2, 1, None).code
    env3 = env2 + [("j", "Int")]
    cc = (f"rule {c}(xs [Int], k Int) Int\n    a = {p}(xs, k).or({d})\n"
          f"    when {q}(xs, k + ({th}))\n        Hold(j) => a + {g.expr('Int', env3 + [('a', 'Int')], 1, None).code}\n        Absent => a\n    end\nend\n")
    params = [("xs", "[Int]"), ("k", "Int")]
    return [((p, params, "Int?"), "optp"), ((q, params, "Int?"), "optq"), ((c, params, "Int"), "plain")], prod + qq + cc


def gen_shape(g, idx, calls):
    """S7: a choice built from scalars, read by `when` with Int, Float and Bool binders."""
    r = g.r
    name = f"sh{idx}"
    params = [("p0", "Int"), ("p1", "Float"), ("p2", "Bool")]
    env = list(params)
    ind = "    "
    lines = [f"{ind}s = Dot(p0)",
             f"{ind}if {g.expr('Bool', env, 1, None).code}",
             f"{ind}    s = Disc(p1, {g.expr('Bool', env, 1, None).code})",
             f"{ind}else if {g.expr('Bool', env, 1, None).code}",
             f"{ind}    s = Pair(p0, {g.expr('Int', env, 1, None).code})",
             f"{ind}else if p2",
             f'{ind}    s = Tag("t{idx}", p0)',
             f"{ind}end",
             f"{ind}when s",
             f"{ind}    Dot(n) => {g.expr('Float', env + [('n', 'Int')], 2, None).code}",
             f"{ind}    Disc(rr, solid) =>",
             f"{ind}        if solid",
             f"{ind}            return {g.expr('Float', env + [('rr', 'Float')], 2, None).code}",
             f"{ind}        end",
             f"{ind}        rr * 2.0",
             f"{ind}    Pair(a, b) => {g.expr('Float', env + [('a', 'Int'), ('b', 'Int')], 2, None).code}",
             f"{ind}    Tag(_, size) => {g.expr('Float', env + [('size', 'Int')], 1, None).code}",
             f"{ind}end"]
    decl = ", ".join(f"{n} {t}" for n, t in params)
    return (name, params, "Float"), f"rule {name}({decl}) Float\n" + "\n".join(lines) + "\nend\n", []


def gen_list(g, idx, calls):
    """Helpers of one Int parameter, handed to map, keep, any and sorted over a [Int] parameter."""
    r = g.r
    name = f"ls{idx}"
    helpers, texts = {}, []
    spec = [("a", "Int"), ("b", "Int"), ("c", "Bool"), ("d", "Float")]
    for suffix, ret in spec:
        hn = f"h{idx}{suffix}"
        e = g.expr(ret, [("p", "Int")], 2, None)
        texts.append(f"rule {hn}(p Int) {ret}\n    {e.code}\nend\n")
        helpers[suffix] = (hn, ret)
    lines = [f"    ys = xs.map({helpers['a'][0]})",
             f"    zs = ys.sorted({helpers['b'][0]})",
             f"    ks = zs.keep({helpers['c'][0]})",
             f"    fs = xs.map({helpers['d'][0]})",
             "    t = fs.len + ks.len",
             "    each q from ks",
             "        t = t + q",
             "    end",
             f"    if zs.any({helpers['c'][0]})",
             "        t += 1",
             "    end",
             f"    if zs.all({helpers['c'][0]})",
             "        t += 2",
             "    end",
             "    t + xs.len"]
    text = f"rule {name}(xs [Int]) Int\n" + "\n".join(lines) + "\nend\n"
    sigs = [(hn, [("p", "Int")], ret) for hn, ret in helpers.values()]
    return (name, [("xs", "[Int]")], "Int"), "\n".join(texts) + text, sigs


def gen_program(seed, fails_weight=1):
    rnd = random.Random(seed)
    g = Gen(rnd)
    entries = []      # (name, params, ret, kind)
    texts = []
    calls, fcalls, ncalls = [], [], []
    nrules = rnd.randint(3, 8)
    # S9: with probability 0.35 two plain rules go in a second module file (mxSEED.hua); main and the second rule call them by qualified name
    mod_name, mod_text = None, None
    if rnd.random() < 0.35:
        mod_name = f"mx{seed}"
        mcalls, mtexts = [], []
        for k in range(2):
            msig, mtext, _ = gen_plain(g, k, list(mcalls), [])
            mcalls.append(msig)
            mtexts.append(mtext)
        mod_text = f"// module for generated program seed {seed} (S9 cross-module calls)\n" + ("use bits\n" if "bits." in "".join(mtexts) else "") + "\n".join(mtexts)
        for msig in mcalls:
            qn = f"{mod_name}.{msig[0]}"
            calls.append((qn, msig[1], msig[2]))
            entries.append((qn, msig[1], msig[2], "xmod"))
    kinds =["plain"] * 6 + ["rec", "wide", "branch", "list", "flow", "opt", "shape"] + ["fails"] * fails_weight + ["nfails"] * max(1, fails_weight // 2)
    if fails_weight > 1:
        kinds += ["tryr"] * (fails_weight - 1)
    else:
        kinds += ["tryr"]
    for i in range(nrules):
        kind = rnd.choice(kinds)
        if kind == "tryr" and not fcalls:
            kind = "fails"
        if kind == "plain":
            sig, text, extra = gen_plain(g, i, list(calls), fcalls)
        elif kind == "rec":
            sig, text, extra = gen_rec(g, i, list(calls))
        elif kind == "wide":
            sig, text, extra = gen_wide(g, i, list(calls))
        elif kind == "branch":
            sig, text, extra = gen_branch(g, i, list(calls))
        elif kind == "shape":
            sig, text, extra = gen_shape(g, i, list(calls))
        elif kind == "flow":
            sig, text, extra = gen_flow(g, i, list(calls), fcalls)
        elif kind == "opt":
            sigs, text = gen_opt(g, i, list(calls))
            for sg, k2 in sigs:
                entries.append((sg[0], sg[1], sg[2], k2))
                if k2 == "plain":
                    calls.append(sg)
            texts.append(text)
            continue
        elif kind == "nfails":
            sig, text, extra = gen_nfails(g, i, list(calls))
            ncalls.append(sig)
            entries.append((sig[0], sig[1], sig[2], "nfails"))
            texts.append(text)
            continue
        elif kind in ("fails", "tryr"):
            if kind == "fails":
                sig, text, extra = gen_fails(g, i, list(calls))
            else:
                sig, text, extra = gen_tryr(g, i, list(calls), fcalls, ncalls)
            fcalls.append(sig)
            entries.append((sig[0], sig[1], sig[2], "fails"))
            texts.append(text)
            continue
        else:
            sig, text, extra = gen_list(g, i, list(calls))
            entries.append((sig[0], sig[1], sig[2], "list"))
            for hn, hparams, hret in extra:
                calls.append((hn, hparams, hret))
                entries.append((hn, hparams, hret, "helper"))
            texts.append(text)
            continue
        calls.append(sig)
        entries.append((sig[0], sig[1], sig[2], kind))
        texts.append(text)
    main = ["rule main(sys)", "    out = sys.out"]
    n = 0

    def args_for(params):
        out = []
        for pn, pt in params:
            if pt == "[Int]":
                out.append("[" + ", ".join(rnd.choice(SMALL) for _ in range(rnd.randint(3, 5))) + "]")
            else:
                out.append(g.lit(pt, rnd.random() < 0.5).code)
        return out

    for name, params, ret, kind in entries:
        if kind == "helper":
            continue   # helpers are used through map/keep/any/sorted below and by the list rule
        for _ in range(rnd.randint(1, 3)):
            a = args_for(params)
            if kind == "nfails":   # S9: a Nothing result read by `when` in main
                main.append(f"    when {name}({', '.join(a)})")
                main.append(f'        Pass(_) => out.print("n{n}")')
                main.append("        Fail(m) => out.print(m)")
                main.append("    end")
                n += 1
                continue
            if kind == "fails":
                dflt = {"Int": "-1", "Float": "-1.0", "Bool": "false"}[ret]
                main.append(f"    x{n} = {name}({', '.join(a)}).or({dflt})")
            else:
                main.append(f"    x{n} = {name}({', '.join(a)})")
            main.append(f"    out.print(x{n})")
            n += 1
    # rules handed to map, keep, any and sorted, with literal items
    for name, params, ret, kind in entries:
        if kind == "helper" and rnd.random() < 0.5:
            items = "[" + ", ".join(rnd.choice(SMALL) for _ in range(rnd.randint(2, 4))) + "]"
            if ret == "Bool":
                main.append(f"    out.print({items}.keep({name}))")
            elif ret == "Int" and rnd.random() < 0.5:
                main.append(f"    out.print({items}.sorted({name}))")
            else:
                main.append(f"    out.print({items}.map({name}))")
    main.append("end")
    head = "// generated by tools/proof/gen_typed.py, seed %d\n\n" % seed
    if "bits." in "".join(texts):
        head += "use bits\n\n"
    if mod_name:
        head += f"use {mod_name}\n\n"
    if any(k == "shape" for _, _, _, k in entries):
        head += SHAPE_DECL + "\n"
    return (head + "\n".join(texts) + "\n" + "\n".join(main) + "\n"), mod_name, mod_text


if __name__ == "__main__":
    out, count = sys.argv[1], int(sys.argv[2])
    rest = sys.argv[3:]
    fw = int(os.environ.get("GEN_FAILS_WEIGHT", "1"))
    if "--fails-weight" in rest:
        k = rest.index("--fails-weight")
        fw = int(rest[k + 1])
        del rest[k:k + 2]
    s0 = int(rest[0]) if rest else 1
    os.makedirs(out, exist_ok=True)
    for s in range(s0, s0 + count):
        text, mod_name, mod_text = gen_program(s, fw)
        with open(os.path.join(out, f"p{s}.hua"), "w", newline="\n") as f:
            f.write(text)
        if mod_name:   # the module sits beside its program, where `use` finds it; the workers only run p*.hua
            with open(os.path.join(out, f"{mod_name}.hua"), "w", newline="\n") as f:
                f.write(mod_text)
