import sys

def norm_path(p: str) -> str:
    is_abs = p.startswith("/")
    st = []
    for seg in p.split("/"):
        if not seg or seg == ".":
            continue
        if seg == "..":
            if st and st[-1] != "..":
                st.pop()
            elif not is_abs:
                st.append("..")
        else:
            st.append(seg)
    joined = "/".join(st)
    if is_abs:
        return "/" + joined
    return joined or "."

for raw in sys.stdin:
    print(norm_path(raw.rstrip("\r\n")))
