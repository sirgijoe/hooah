import sys

def eval_rpn(text: str) -> str:
    st = []
    for tk in text.split():
        if tk in ("+", "-", "*", "/"):
            if len(st) < 2:
                return "ERR"
            b, a = st.pop(), st.pop()
            if tk == "+":
                st.append(a + b)
            elif tk == "-":
                st.append(a - b)
            elif tk == "*":
                st.append(a * b)
            else:
                if b == 0:
                    return "ERR"
                st.append(int(a / b))
        else:
            try:
                st.append(int(tk))
            except ValueError:
                return "ERR"
    return str(st[0]) if len(st) == 1 else "ERR"

print(eval_rpn(sys.stdin.read()))
