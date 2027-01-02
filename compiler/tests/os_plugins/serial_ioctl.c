/* serial_ioctl.c: linked into the serial test program with -Wl,--wrap=ioctl (Linux). A pseudo-terminal has no control lines and always
   has 8 data bits and no parity, so this stands in for a real port there: the lines are a loopback plug (CTS follows RTS, DSR and DCD
   follow DTR), and the settings are kept as asked and written to stderr. */
#include <stdio.h>
#include <stdarg.h>
#include <sys/ioctl.h>
#include <asm/termbits.h>

int __real_ioctl(int fd, unsigned long req, ...);

static int lines = TIOCM_DTR | TIOCM_RTS, asked;
static struct termios2 want;

int __wrap_ioctl(int fd, unsigned long req, ...) {
    va_list a;
    void* p;
    int r;
    va_start(a, req); p = va_arg(a, void*); va_end(a);
    if (req == TIOCMBIS) { lines |= *(int*)p; return 0; }
    if (req == TIOCMBIC) { lines &= ~*(int*)p; return 0; }
    if (req == TIOCMGET) { *(int*)p = lines | (lines & TIOCM_RTS ? TIOCM_CTS : 0) | (lines & TIOCM_DTR ? TIOCM_DSR | TIOCM_CAR : 0); return 0; }
    r = __real_ioctl(fd, req, p);
    if (req == TCSETS2 && r == 0) {
        want = *(struct termios2*)p; asked = 1;
        tcflag_t c = want.c_cflag, size = c & CSIZE;
        fprintf(stderr, "set %u %d%c%d %s %s\n", want.c_ospeed, size == CS5 ? 5 : size == CS6 ? 6 : size == CS7 ? 7 : 8,
                !(c & PARENB) ? 'N' : c & CMSPAR ? (c & PARODD ? 'M' : 'S') : c & PARODD ? 'O' : 'E', c & CSTOPB ? 2 : 1,
                c & CRTSCTS ? "rtscts" : want.c_iflag & IXON ? "xonxoff" : "-", want.c_iflag & INPCK ? "check" : "-");
    }
    if (req == TCGETS2 && r == 0 && asked) *(struct termios2*)p = want;
    return r;
}
