#!/usr/bin/env python3
"""Small program generator for the H3 typed-vs-boxed fuzz check (tools/proof/fuzz_typed.sh).
Usage: python3 -I tools/proof/gen_typed.py OUTDIR COUNT [SEED0]   writes OUTDIR/p<seed>.hua for seeds SEED0 .. SEED0+COUNT-1 (default SEED0 1).
Every program is a function of its seed. Programs hold 2 to 5 rules over Int, Float, Bool and [Int] parameters with `if`, `while`, `each`, boxed locals,
Int/Float mixing, calls between rules, and constants chosen to hit the edges (MAX, MIN, 3037000500, 2^53 +- 1, 0.1, 1e308). `main` prints each result, so a program that
faults stops at its first fault. About a third end in a fault.
Order rule (H3-DESIGN.md section 7): two operands of one operator are not both able to fault with different messages, and a call is never beside an operand that can fault.
"""
import random, sys, os

INTS = ["0", "1", "-1", "2", "3", "7", "-5", "100", "255", "9223372036854775807", "-9223372036854775808", "9223372036854775806",
        "3037000500", "9007199254740991", "9007199254740993", "-3037000500"]
SMALL = ["0", "1", "-1", "2", "3", "7", "-5", "100", "255"]
FLTS = ["0.0", "1.0", "-1.5", "0.1", "2.5", "100.0", "0.30000000000000004", "-0.0", "1" + "0" * 308 + ".0", "123456789.125"]
SMALLF = ["0.0", "1.0", "-1.5", "0.1", "2.5", "100.0"]


class E:
    def __init__(self, code, ty, faults=(), call=False):
        self.code, self.ty, self.faults, self.call = code, ty, frozenset(faults), call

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

    def lit(self, ty, small=False):
        r = self.r
        if ty == "Int":
            return E(r.choice(SMALL if (small or r.random() < 0.6) else INTS), "Int")
        if ty == "Float":
            v = r.choice(SMALLF if (small or r.random() < 0.7) else FLTS)
            return E(v, "Float")
        return E(r.choice(["true", "false"]), "Bool")

    def leaf(self, ty, env, small=False):
        r = self.r
        cands = [n for n, t in env if t == ty]
        if ty == "Int":
            cands += [f"{n}.len" for n, t in env if t == "[Int]"]
            cands += [f"{n}[{r.randint(0, 2)}]" for n, t in env if t == "[Int]"]
        if cands and r.random() < 0.65:
            return E(r.choice(cands), ty)
        return self.lit(ty, small)

    def pair(self, ty_l, ty_r, env, d, calls, small=False):
        l = self.expr(ty_l, env, d - 1, calls, small)
        rr = self.expr(ty_r, env, d - 1, calls, small)
        if not compatible(l, rr):
            rr = self.leaf(ty_r, env, small)
        return l, rr

    def expr(self, ty, env, d, calls, small=False):
        r = self.r
        if d <= 0 or r.random() < 0.2:
            return self.leaf(ty, env, small)
        if ty == "Int":
            k = r.choice(["+", "-", "*", "div", "%", "neg", "floor", "call", "if0"])
            if k in ("+", "-", "*"):
                l, rr = self.pair("Int", "Int", env, d, calls, small)
                return E(f"({l.code} {k} {rr.code})", "Int", l.faults | rr.faults | {"ovf"}, l.call or rr.call)
            if k in ("div", "%"):
                l, rr = self.pair("Int", "Int", env, d, calls, small)
                cls = "idiv" if k == "div" else "irem"
                return E(f"({l.code} {k} {rr.code})", "Int", l.faults | rr.faults | {cls, "ovf"}, l.call or rr.call)
            if k == "neg":
                x = self.expr("Int", env, d - 1, calls, small)
                return E(f"(-({x.code}))", "Int", x.faults | {"ovf"}, x.call)
            if k == "floor":
                x = self.expr("Float", env, d - 1, calls, True)
                return E(f"({x.code}).floor", "Int", x.faults | {"ovf"}, x.call)
            if k == "call" and calls:
                return self.call("Int", env, d, calls) or self.leaf(ty, env, small)
            return self.leaf(ty, env, small)
        if ty == "Float":
            k = r.choice(["+", "-", "*", "/", "neg", "mix", "float", "call"])
            if k in ("+", "-", "*"):
                l, rr = self.pair("Float", "Float", env, d, calls, True)
                return E(f"({l.code} {k} {rr.code})", "Float", l.faults | rr.faults | {"fl"}, l.call or rr.call)
            if k == "/":
                l, rr = self.pair(r.choice(["Float", "Int"]), r.choice(["Float", "Int"]), env, d, calls, True)
                return E(f"({l.code} / {rr.code})", "Float", l.faults | rr.faults | {"fl", "fdiv"}, l.call or rr.call)
            if k == "neg":
                x = self.expr("Float", env, d - 1, calls, small)
                return E(f"(-({x.code}))", "Float", x.faults | {"fl"}, x.call)
            if k == "mix":
                l, rr = self.pair("Int", "Float", env, d, calls, True)
                op = r.choice(["+", "-", "*"])
                return E(f"({l.code} {op} {rr.code})", "Float", l.faults | rr.faults | {"fl", "ovf"}, l.call or rr.call)
            if k == "float":
                x = self.expr("Int", env, d - 1, calls, True)
                return E(f"Float({x.code})", "Float", x.faults, x.call)
            if k == "call" and calls:
                return self.call("Float", env, d, calls) or self.leaf(ty, env, small)
            return self.leaf(ty, env, small)
        # Bool
        k = r.choice(["cmpi", "cmpf", "cmpm", "not", "and", "or", "eqb", "empty", "call"])
        if k == "cmpi":
            l, rr = self.pair("Int", "Int", env, d, calls, small)
            op = r.choice(["<", "<=", ">", ">=", "==", "!="])
            return E(f"({l.code} {op} {rr.code})", "Bool", l.faults | rr.faults, l.call or rr.call)
        if k == "cmpf":
            l, rr = self.pair("Float", "Float", env, d, calls, True)
            op = r.choice(["<", "<=", ">", ">=", "==", "!="])
            return E(f"({l.code} {op} {rr.code})", "Bool", l.faults | rr.faults, l.call or rr.call)
        if k == "cmpm":
            l, rr = self.pair("Int", "Float", env, d, calls, True)
            op = r.choice(["<", "<=", ">", ">=", "==", "!="])
            if r.random() < 0.5:
                return E(f"({rr.code} {op} {l.code})", "Bool", l.faults | rr.faults, l.call or rr.call) if not (l.call or rr.call) else E(f"({l.code} {op} {rr.code})", "Bool", l.faults | rr.faults, True)
            return E(f"({l.code} {op} {rr.code})", "Bool", l.faults | rr.faults, l.call or rr.call)
        if k == "not":
            x = self.expr("Bool", env, d - 1, calls, small)
            return E(f"(not {x.code})", "Bool", x.faults, x.call)
        if k in ("and", "or"):   # left to right in both modes; the right side runs only when needed
            l = self.expr("Bool", env, d - 1, calls, small)
            rr = self.expr("Bool", env, d - 1, calls, small)
            if l.call and rr.call:
                rr = self.leaf("Bool", env)
            return E(f"({l.code} {k} {rr.code})", "Bool", l.faults | rr.faults, l.call or rr.call)
        if k == "eqb":
            l, rr = self.pair("Bool", "Bool", env, d, calls, small)
            return E(f"({l.code} {r.choice(['==', '!='])} {rr.code})", "Bool", l.faults | rr.faults, l.call or rr.call)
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


def gen_rule(g, idx, calls):
    r = g.r
    name = f"r{idx}"
    params = []
    for k in range(r.randint(1, 3)):
        params.append((f"p{k}", r.choice(["Int", "Int", "Float", "Bool", "[Int]"])))
    ret = r.choice(["Int", "Int", "Float", "Bool"])
    env = list(params)
    lines = []
    ind = "    "
    nloc = r.randint(0, 3)
    locs = []
    for k in range(nloc):
        t = r.choice(["Int", "Float", "Bool"])
        e = g.expr(t, env, 2, calls)
        lines.append(f"{ind}v{k} = {e.code}")
        env.append((f"v{k}", t)); locs.append((f"v{k}", t))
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
    return (name, params, ret), f"rule {name}({decl}) {ret}\n" + "\n".join(lines) + "\nend\n"


def gen_program(seed):
    rnd = random.Random(seed)
    g = Gen(rnd)
    rules, calls = [], []
    for i in range(rnd.randint(2, 5)):
        sig, text = gen_rule(g, i, list(calls))
        rules.append(text); calls.append(sig)
    main = ["rule main(sys)", "    out = sys.out"]
    n = 0
    for sig in calls:
        name, params, ret = sig
        for _ in range(rnd.randint(1, 3)):
            args = []
            for pn, pt in params:
                if pt == "[Int]":
                    args.append("[" + ", ".join(rnd.choice(SMALL) for _ in range(rnd.randint(3, 5))) + "]")
                else:
                    args.append(g.lit(pt, rnd.random() < 0.5).code)
            main.append(f"    x{n} = {name}({', '.join(args)})")
            main.append(f"    out.print(x{n})")
            n += 1
    main.append("end")
    return "// generated by tools/proof/gen_typed.py, seed %d\n\n" % seed + "\n".join(rules) + "\n" + "\n".join(main) + "\n"


if __name__ == "__main__":
    out, count = sys.argv[1], int(sys.argv[2])
    s0 = int(sys.argv[3]) if len(sys.argv) > 3 else 1
    os.makedirs(out, exist_ok=True)
    for s in range(s0, s0 + count):
        with open(os.path.join(out, f"p{s}.hua"), "w", newline="\n") as f:
            f.write(gen_program(s))
