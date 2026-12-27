# usage: parent.py <KILL|TERM|HUP|INT|tty> <program> <args..>: starts the program, waits for its line "ready", ends it by the signal (tty: Ctrl-C on a
# terminal of its own) and says whether its output then ended within 100 ms (a process that still held it would keep a reader waiting).
import os, pty, select, signal, sys, time

how, argv = sys.argv[1], sys.argv[2:]


def become():
    for name in ("HUP", "INT", "TERM", "PIPE"):   # whatever ran this test may ignore them (nohup, a job in the background)
        signal.signal(getattr(signal, "SIG" + name), signal.SIG_DFL)
    os.execv(argv[0], argv)


if how == "tty":
    pid, fd = pty.fork()
    if pid == 0:
        become()
else:
    fd, wr = os.pipe()
    pid = os.fork()
    if pid == 0:
        os.dup2(wr, 1)
        become()
    os.close(wr)


def read(wait):
    if not select.select([fd], [], [], wait)[0]:
        return None
    try:
        return os.read(fd, 4096)
    except OSError:   # Linux: a terminal nobody holds any more
        return b""


got = b""
while b"ready" not in got:
    more = read(20)
    if not more:
        sys.exit("it never said ready: %r" % got)
    got += more
time.sleep(0.5)
if how == "tty":
    os.write(fd, b"\x03")
else:
    os.kill(pid, getattr(signal, "SIG" + how))
t0 = time.monotonic()
os.waitpid(pid, 0)
while True:
    more = read(5)
    if more is None:
        sys.exit("its output is still open after 5 s")
    if more == b"":
        break
ms = (time.monotonic() - t0) * 1000
# macOS takes about 600 ms to close a terminal even for a program with no children (measured: 603 ms)
limit = 1500 if how == "tty" and sys.platform == "darwin" else 100
print("its output ended in time" if ms < limit else "its output ended after %d ms" % ms)
