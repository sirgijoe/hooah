/* serial_peer.c: the other end of a serial line for the tests of plugins/serial, on a pseudo-terminal pair (Linux and macOS).
   serial_peer <program> [args..]  runs the program with the port's path as one more argument and does what the program asks over the
   line, one command a line; its exit status is the program's. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <poll.h>
#include <time.h>
#include <sys/wait.h>
#ifdef __linux__
#include <sys/ioctl.h>
#include <asm/termbits.h>
#else
#include <termios.h>
#endif

static void nap(int ms) { struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000 }; nanosleep(&t, NULL); }
static void put(int fd, const void* p, size_t n) {
    const char* c = p;
    while (n) {
        ssize_t k = write(fd, c, n);
        if (k > 0) { c += k; n -= (size_t)k; }
        else if (k < 0 && errno != EAGAIN && errno != EINTR) return;
        else { struct pollfd f = { fd, POLLOUT, 0 }; poll(&f, 1, 100); }
    }
}
/* the settings the port now has, as the kernel holds them */
static void settings(int master, int slave) {
    char line[160];
#ifdef __linux__
    struct termios2 t;
    if (ioctl(slave, TCGETS2, &t) != 0) { put(master, "?\n", 2); return; }
    snprintf(line, sizeof line, "%u stop%d %s %s %s\n", t.c_ospeed, t.c_cflag & CSTOPB ? 2 : 1, t.c_cflag & CRTSCTS ? "rtscts" : "-",
             t.c_iflag & IXON ? "ixon" : "-", t.c_lflag & (ICANON | ECHO) ? "cooked" : "raw");
#else
    struct termios t;
    if (tcgetattr(slave, &t) != 0) { put(master, "?\n", 2); return; }
    snprintf(line, sizeof line, "%u stop%d %s %s %s\n", (unsigned)cfgetospeed(&t), t.c_cflag & CSTOPB ? 2 : 1,
             (t.c_cflag & (CCTS_OFLOW | CRTS_IFLOW)) ? "rtscts" : "-", t.c_iflag & IXON ? "ixon" : "-", t.c_lflag & (ICANON | ECHO) ? "cooked" : "raw");
#endif
    put(master, line, strlen(line));
}

int main(int argc, char** argv) {
    char cmd[64], path[128];
    size_t len = 0;
    int master, slave, status = 0, stalled = 0, binary = 0;
    pid_t child;
    if (argc < 2) return 2;
    signal(SIGPIPE, SIG_IGN);
    alarm(120);
    master = posix_openpt(O_RDWR | O_NOCTTY);
    if (master < 0 || grantpt(master) || unlockpt(master)) { perror("serial_peer: no pseudo-terminal"); return 2; }
    snprintf(path, sizeof path, "%s", ptsname(master));
    slave = open(path, O_RDWR | O_NOCTTY);   /* kept open, so the line does not hang up between two opens of the program */
    if (slave < 0) { perror("serial_peer: slave"); return 2; }
    fcntl(master, F_SETFD, FD_CLOEXEC); fcntl(slave, F_SETFD, FD_CLOEXEC);
    fcntl(master, F_SETFL, O_NONBLOCK);
    child = fork();
    if (child == 0) {
        char** a = calloc((size_t)argc + 1, sizeof *a);
        memcpy(a, argv + 1, (size_t)(argc - 1) * sizeof *a);
        a[argc - 1] = path;
        execv(a[0], a);
        perror("serial_peer: exec");
        _exit(127);
    }
    for (;;) {
        struct pollfd f = { master, POLLIN, 0 };
        char c;
        int n;
        if (waitpid(child, &status, WNOHANG) == child) break;
        if (master < 0 || stalled) { nap(20); continue; }
        if (poll(&f, 1, 20) <= 0) continue;
        if (read(master, &c, 1) != 1) { nap(5); continue; }
        if (binary) { put(master, &c, 1); binary--; continue; }
        if (c != '\n') { if (len < sizeof cmd - 1) cmd[len++] = c; continue; }
        cmd[len] = 0; len = 0;
        if (!strcmp(cmd, "ping")) put(master, "pong\n", 5);
        else if (!strcmp(cmd, "settings")) settings(master, slave);
        else if (sscanf(cmd, "later %d", &n) == 1) { nap(n); put(master, "x", 1); }
        else if (sscanf(cmd, "bin %d", &n) == 1) binary = n;
        else if (!strcmp(cmd, "two")) put(master, "ab", 2);
        else if (sscanf(cmd, "xoff %d", &n) == 1) { put(master, "\023s", 2); nap(n); put(master, "\021", 1); }
        else if (!strcmp(cmd, "stall")) stalled = 1;
        else if (!strcmp(cmd, "bye")) put(master, "bye", 3);
        else if (!strcmp(cmd, "now")) { close(slave); close(master); slave = master = -1; }
        else fprintf(stderr, "serial_peer: unknown command %s\n", cmd);
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}
