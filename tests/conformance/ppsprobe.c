/* SPDX-License-Identifier: Apache-2.0 */
/* ppsprobe: the small C helper of the conformance suite (docs/TESTING.md section 4).
 * It performs the operations a shell cannot express: reads with an exact buffer
 * size, reads with a timeout, ionotify(), poll(), select(), fcntl(), ioctl(),
 * signals, priorities and paired writer/reader loops. Data goes to stdout; the
 * result line "rc=<n> err=<NAME> ms=<elapsed>" goes to stderr. Run it on the
 * QNX guest with tests/conformance/run.sh. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/procfs.h>
#include <sys/iofunc.h>
#include <sys/neutrino.h>
#include <sys/select.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static unsigned long long now_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000u + (unsigned long long)ts.tv_nsec / 1000000u;
}

static const char *ename(int e)
{
    switch (e) {
    case 0: return "OK";
    case EINVAL: return "EINVAL";
    case ENOENT: return "ENOENT";
    case EEXIST: return "EEXIST";
    case ENOTEMPTY: return "ENOTEMPTY";
    case EACCES: return "EACCES";
    case ENAMETOOLONG: return "ENAMETOOLONG";
    case EFBIG: return "EFBIG";
    case ENOSPC: return "ENOSPC";
    case ENFILE: return "ENFILE";
    case EMSGSIZE: return "EMSGSIZE";
    case EINTR: return "EINTR";
    case ETIMEDOUT: return "ETIMEDOUT";
    case ENOTSUP: return "ENOTSUP";
    case EAGAIN: return "EAGAIN";
    case EBADF: return "EBADF";
    case ENOSYS: return "ENOSYS";
    case EISDIR: return "EISDIR";
    case EIO: return "EIO";
    case EPERM: return "EPERM";
    case EBUSY: return "EBUSY";
    default: return "E?";
    }
}

static void result(long rc, int err, unsigned long long t0)
{
    fprintf(stderr, "rc=%ld err=%s ms=%llu\n", rc, ename(err), now_ms() - t0);
}

/* read once, optionally with a timeout in ms (0: none) */
static long timed_read(int fd, char *buf, size_t n, unsigned ms, int *err)
{
    long r;

    if (ms) {
        uint64_t ns = (uint64_t)ms * 1000000u;

        TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_REPLY, NULL, &ns, NULL);
    }
    r = read(fd, buf, n);
    *err = r < 0 ? errno : 0;
    return r;
}

static void dump(const char *b, long n)
{
    if (n > 0)
        fwrite(b, 1, (size_t)n, stdout);
    fflush(stdout);
}

/* one read takes whatever is pending; a second one would block on a ?wait descriptor */
static int drain(int fd)
{
    char b[65536];

    return read(fd, b, sizeof b) > 0;
}

/* ---- commands ------------------------------------------------------------ */

static int cmd_read(int argc, char **argv)         /* read PATH BUFSZ [COUNT] */
{
    size_t sz = (size_t)atol(argv[1]);
    int count = argc > 2 ? atoi(argv[2]) : 1, err = 0, fd = open(argv[0], O_RDONLY);
    char *b = malloc(sz ? sz : 1);
    long r = -1;
    unsigned long long t0 = now_ms();

    if (fd < 0) {
        result(-1, errno, t0);
        return 0;
    }
    for (int i = 0; i < count; i++) {
        r = timed_read(fd, b, sz, 0, &err);
        dump(b, r);
        if (r < 0)
            break;
    }
    result(r, err, t0);
    return 0;
}

static int cmd_readtmo(int argc, char **argv)      /* readtmo PATH MS [SKIPFIRST] : read once with a timeout */
{
    unsigned long long t0 = now_ms();
    int fd = open(argv[0], O_RDONLY), err = 0;
    char b[65536];
    long r;

    (void)argc;
    if (fd < 0) {
        result(-1, errno, t0);
        return 0;
    }
    if (argc > 2 && atoi(argv[2]))
        drain(fd);
    t0 = now_ms();
    r = timed_read(fd, b, sizeof b, (unsigned)atoi(argv[1]), &err);
    dump(b, r);
    result(r, err, t0);
    return 0;
}

static int cmd_blockmode(int argc, char **argv)    /* blockmode PATH fcntl|ioctl MS */
{
    unsigned long long t0;
    int fd = open(argv[0], O_RDONLY), err = 0;
    char b[65536];
    long r;

    (void)argc;
    if (fd < 0) {
        result(-1, errno, now_ms());
        return 0;
    }
    drain(fd);
    t0 = now_ms();
    r = timed_read(fd, b, sizeof b, 200, &err);
    fprintf(stderr, "before: rc=%ld err=%s\n", r, ename(err));
    if (!strcmp(argv[1], "fcntl")) {
        int fl = fcntl(fd, F_GETFL);

        fcntl(fd, F_SETFL, fl & ~O_NONBLOCK);
    } else {
        int zero = 0;

        ioctl(fd, FIONBIO, &zero);
    }
    t0 = now_ms();
    r = timed_read(fd, b, sizeof b, (unsigned)atoi(argv[2]), &err);
    dump(b, r);
    result(r, err, t0);
    return 0;
}

static int cmd_write(int argc, char **argv)        /* write PATH [-t] [-c] [-x]  (stdin is the payload) */
{
    int fl = O_WRONLY;
    char *b = malloc(1 << 20);
    size_t n = 0;
    long r;
    unsigned long long t0 = now_ms();

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-t")) fl |= O_TRUNC;
        if (!strcmp(argv[i], "-c")) fl |= O_CREAT;
        if (!strcmp(argv[i], "-x")) fl |= O_EXCL | O_CREAT;
    }
    while ((r = read(0, b + n, (1 << 20) - n)) > 0)
        n += (size_t)r;
    int fd = open(argv[0], fl, 0644);

    if (fd < 0) {
        result(-1, errno, t0);
        return 0;
    }
    r = write(fd, b, n);
    result(r, r < 0 ? errno : 0, t0);
    return 0;
}

static int cmd_open(int argc, char **argv)         /* open PATH [creat|excl|trunc|wr] */
{
    int fl = O_RDONLY;
    unsigned long long t0 = now_ms();

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "creat")) fl |= O_CREAT;
        if (!strcmp(argv[i], "excl")) fl |= O_CREAT | O_EXCL;
        if (!strcmp(argv[i], "trunc")) fl |= O_TRUNC;
        if (!strcmp(argv[i], "wr")) fl = (fl & ~O_RDONLY) | O_RDWR;
    }
    int fd = open(argv[0], fl, 0644);

    result(fd, fd < 0 ? errno : 0, t0);
    if (fd >= 0)
        close(fd);
    return 0;
}

static int cmd_ftrunc(int argc, char **argv)       /* ftrunc PATH */
{
    unsigned long long t0 = now_ms();
    int fd = open(argv[0], O_RDWR);
    int r;

    (void)argc;
    if (fd < 0) {
        result(-1, errno, t0);
        return 0;
    }
    r = ftruncate(fd, 0);
    result(r, r < 0 ? errno : 0, t0);
    return 0;
}

static int cmd_seek(int argc, char **argv)         /* seek PATH : lseek then read all */
{
    unsigned long long t0 = now_ms();
    int fd = open(argv[0], O_RDONLY), err = 0;
    char b[65536];
    off_t o;
    long r;

    (void)argc;
    if (fd < 0) {
        result(-1, errno, t0);
        return 0;
    }
    o = lseek(fd, 5, SEEK_SET);
    fprintf(stderr, "lseek=%ld err=%s\n", (long)o, ename(o < 0 ? errno : 0));
    r = timed_read(fd, b, sizeof b, 0, &err);
    dump(b, r);
    result(r, err, t0);
    return 0;
}

static int cmd_ionotify(int argc, char **argv)     /* ionotify PATH MS1 MS2 : T-ION-001, T-ION-002 */
{
    int fd = open(argv[0], O_RDONLY), chid = ChannelCreate(0), coid;
    struct sigevent ev;
    struct _pulse p;
    int r;

    (void)argc;
    if (fd < 0 || chid < 0)
        return 1;
    coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    SIGEV_PULSE_INIT(&ev, coid, SIGEV_PULSE_PRIO_INHERIT, 7, 0);
    if (MsgRegisterEvent(&ev, fd) != 0)
        perror("MsgRegisterEvent");
    drain(fd);
    r = ionotify(fd, _NOTIFY_ACTION_POLLARM, _NOTIFY_COND_INPUT, &ev);
    printf("ARMED ready=%d\n", r > 0 && (r & _NOTIFY_COND_INPUT));
    for (int round = 1; round <= 2; round++) {
        uint64_t ns = (uint64_t)atoi(argv[round]) * 1000000u;
        unsigned long long t0 = now_ms();

        TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_RECEIVE, NULL, &ns, NULL);
        r = MsgReceive(chid, &p, sizeof p, NULL);
        if (r == 0 && p.code == 7)
            printf("PULSE%d ms=%llu\n", round, now_ms() - t0);
        else
            printf("NOPULSE%d (r=%d errno=%s code=%d)\n", round, r, ename(r < 0 ? errno : 0), r == 0 ? p.code : -1);
    }
    r = ionotify(fd, _NOTIFY_ACTION_POLLARM, _NOTIFY_COND_INPUT, &ev);
    printf("REARM ready=%d\n", r > 0 && (r & _NOTIFY_COND_INPUT));
    return 0;
}

static int cmd_poll(int argc, char **argv)         /* poll|select PATH MS DRAIN */
{
    int fd = open(argv[0], O_RDONLY), ms = atoi(argv[1]), dr = argc > 2 ? atoi(argv[2]) : 0, r;
    unsigned long long t0 = now_ms();

    if (fd < 0) {
        result(-1, errno, t0);
        return 0;
    }
    if (dr)
        drain(fd);
    t0 = now_ms();
    if (!strcmp(argv[-1], "poll")) {
        struct pollfd pf = {fd, POLLIN, 0};

        r = poll(&pf, 1, ms);
        printf("poll n=%d revents=%s%s\n", r, (pf.revents & POLLIN) ? "POLLIN " : "",
               (pf.revents & POLLRDNORM) ? "POLLRDNORM" : "");
    } else {
        fd_set rs;
        struct timeval tv = {ms / 1000, (ms % 1000) * 1000};

        FD_ZERO(&rs);
        FD_SET(fd, &rs);
        r = select(fd + 1, &rs, NULL, NULL, &tv);
        printf("select n=%d set=%d\n", r, r > 0 && FD_ISSET(fd, &rs));
    }
    result(r, r < 0 ? errno : 0, t0);
    return 0;
}

static int cmd_indep(int argc, char **argv)        /* indep PATH : T-ION-005 */
{
    int f1 = open(argv[0], O_RDONLY), f2 = open(argv[0], O_RDONLY);
    struct pollfd p[2] = {{f1, POLLIN, 0}, {f2, POLLIN, 0}};

    (void)argc;
    drain(f1);
    poll(p, 2, 0);
    printf("fd1=%d fd2=%d\n", (p[0].revents & POLLIN) != 0, (p[1].revents & POLLIN) != 0);
    return 0;
}

static void on_alarm(int s)
{
    (void)s;
}

static int cmd_eintr(int argc, char **argv)        /* eintr PATH MS : blocking read ended by a signal */
{
    struct sigaction sa;
    int fd = open(argv[0], O_RDONLY), err = 0;
    char b[65536];
    long r;
    unsigned long long t0;

    (void)argc;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_alarm;
    sigaction(SIGALRM, &sa, NULL);
    drain(fd);
    alarm((unsigned)atoi(argv[1]));
    t0 = now_ms();
    r = timed_read(fd, b, sizeof b, 10000, &err);
    result(r, err, t0);
    return 0;
}

/* writeloop PATH COUNT BASE : write "a:n:K\nb:n:K\n" for K = BASE .. BASE+COUNT-1 */
static int cmd_writeloop(int argc, char **argv)
{
    int fd = open(argv[0], O_WRONLY | O_CREAT, 0666);
    long n = atol(argv[1]), base = atol(argv[2]), bad = 0;
    char b[64];

    (void)argc;
    for (long k = base; k < base + n; k++) {
        int l = snprintf(b, sizeof b, "a:n:%ld\nb:n:%ld\n", k, k);

        if (write(fd, b, (size_t)l) != l)
            bad++;
    }
    printf("writes=%ld failed=%ld\n", n, bad);
    return 0;
}

/* torn PATH COUNT : read the object COUNT times; a and b must be equal each time */
static int cmd_torn(int argc, char **argv)
{
    long n = atol(argv[1]), ok = 0, torn = 0, empty = 0;

    (void)argc;
    for (long i = 0; i < n; i++) {
        char b[256];
        int fd = open(argv[0], O_RDONLY);
        long r;
        long a = -1, bb = -2;

        if (fd < 0) {
            empty++;
            continue;
        }
        r = read(fd, b, sizeof b - 1);
        close(fd);
        if (r <= 0) {
            empty++;
            continue;
        }
        b[r] = 0;
        for (char *p = strtok(b, "\n"); p; p = strtok(NULL, "\n")) {
            if (!strncmp(p, "a:n:", 4)) a = atol(p + 4);
            if (!strncmp(p, "b:n:", 4)) bb = atol(p + 4);
        }
        if (a == bb)
            ok++;
        else
            torn++;
    }
    printf("reads=%ld consistent=%ld torn=%ld empty=%ld\n", n, ok, torn, empty);
    return 0;
}

/* waitreader PATH PRIO LABEL : block on a ?wait read at a given priority, print the wake time */
static int cmd_waitreader(int argc, char **argv)
{
    int fd, err = 0;
    char b[65536];
    struct sched_param sp;
    long r;

    (void)argc;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = atoi(argv[1]);
    sched_setscheduler(0, SCHED_RR, &sp);
    fd = open(argv[0], O_RDONLY);
    drain(fd);
    printf("READY %s\n", argv[2]);
    fflush(stdout);
    r = timed_read(fd, b, sizeof b, 10000, &err);
    {
        struct timespec ts;

        clock_gettime(CLOCK_MONOTONIC, &ts);
        printf("GOT %s %lld rc=%ld err=%s\n", argv[2],
               (long long)ts.tv_sec * 1000000000ll + ts.tv_nsec, r, ename(err));
    }
    return 0;
}

/* stat PATH : size and mtime from stat() */
static int cmd_stat(int argc, char **argv)
{
    struct stat st;
    int r = stat(argv[0], &st);

    (void)argc;
    if (r) {
        result(-1, errno, now_ms());
        return 0;
    }
    printf("size=%lld mtime=%lld mode=%o isdir=%d\n", (long long)st.st_size, (long long)st.st_mtime,
           st.st_mode & 07777, S_ISDIR(st.st_mode) != 0);
    return 0;
}

static int cmd_nread(int argc, char **argv)        /* nread PATH : non-blocking style: read until 0, count reads */
{
    int fd = open(argv[0], O_RDONLY), n = 0, err = 0;
    char b[65536];
    long r;
    unsigned long long t0 = now_ms();

    (void)argc;
    if (fd < 0) {
        result(-1, errno, t0);
        return 0;
    }
    while ((r = timed_read(fd, b, sizeof b, 1000, &err)) > 0) {
        dump(b, r);
        n++;
    }
    fprintf(stderr, "reads_with_data=%d\n", n);
    result(r, err, t0);
    return 0;
}

/* msgsize PATH SMALL BIG : a read with a too small buffer, then a big one on the same descriptor */
static int cmd_msgsize(int argc, char **argv)
{
    int fd = open(argv[0], O_RDONLY), err = 0;
    size_t small = (size_t)atol(argv[1]), big = (size_t)atol(argv[2]);
    char *b = malloc(big);
    long r;
    unsigned long long t0 = now_ms();

    (void)argc;
    if (fd < 0) {
        result(-1, errno, t0);
        return 0;
    }
    r = timed_read(fd, b, small, 0, &err);
    fprintf(stderr, "small: rc=%ld err=%s\n", r, ename(err));
    r = timed_read(fd, b, big, 0, &err);
    dump(b, r);
    result(r, err, t0);
    return 0;
}

/* delrw PATH : read, unlink the object, then read twice and write on the open descriptor */
static int cmd_delrw(int argc, char **argv)
{
    int fd = open(argv[0], O_RDWR), err = 0;
    char b[4096];
    long r;
    unsigned long long t0 = now_ms();

    (void)argc;
    if (fd < 0) {
        result(-1, errno, t0);
        return 0;
    }
    drain(fd);
    if (unlink(argv[0]) != 0) {
        result(-1, errno, t0);
        return 0;
    }
    r = timed_read(fd, b, sizeof b, 1000, &err);
    fprintf(stderr, "read after delete: rc=%ld err=%s\n", r, ename(err));
    dump(b, r);
    r = timed_read(fd, b, sizeof b, 1000, &err);
    fprintf(stderr, "second read after delete: rc=%ld err=%s\n", r, ename(err));
    r = write(fd, "a:n:1\n", 6);
    result(r, r < 0 ? errno : 0, t0);
    return 0;
}

/* ---- script: a tiny interpreter that keeps several descriptors open at once ---
 * One command per line on stdin; "%ID%" is replaced by the last number read with
 * readid. Output (stdout) is what the test compares with its own expected text.
 *   open NAME MODE PATH      MODE letters: r w (both: rw) c=O_CREAT t=O_TRUNC; failure prints
 *   try NAME MODE PATH       like open, but always prints "[NAME open ok]" or the error
 *   read NAME [BUFSZ]        "[NAME read]" + data, "[NAME empty]" (0 bytes) or "[NAME err=E]"
 *   readid NAME              read, and remember the first line as %ID%
 *   readtmo NAME MS [BUFSZ]  read with a timeout; the elapsed time goes to stderr
 *   write NAME TEXT          TEXT with \n and \\ escapes; prints only on failure
 *   close NAME | unlink PATH | sleep MS | echo TEXT                                    */
#define SC_MAXFD 16
#define SC_LINE 16384

static struct { char name[16]; int fd; } sc_fd[SC_MAXFD];
static char sc_id[32];

static int sc_find(const char *name)
{
    for (int i = 0; i < SC_MAXFD; i++)
        if (sc_fd[i].fd > 0 && !strcmp(sc_fd[i].name, name))
            return sc_fd[i].fd;
    return -1;
}

static void sc_unescape(char *s)
{
    char *o = s;

    for (; *s; s++) {
        if (*s == '\\' && s[1] == 'n') {
            *o++ = '\n';
            s++;
        } else if (*s == '\\' && s[1] == '\\') {
            *o++ = '\\';
            s++;
        } else {
            *o++ = *s;
        }
    }
    *o = 0;
}

static int sc_read(const char *name, long bufsz, unsigned ms, int keep_id)
{
    int fd = sc_find(name), err = 0;
    char *b;
    long r;
    unsigned long long t0 = now_ms();

    if (fd < 0) {
        printf("[%s err=NOFD]\n", name);
        return 1;
    }
    b = malloc((size_t)bufsz + 1);
    r = timed_read(fd, b, (size_t)bufsz, ms, &err);
    if (r > 0) {
        b[r] = 0;
        printf("[%s read]\n", name);
        fwrite(b, 1, (size_t)r, stdout);
        if (keep_id) {
            snprintf(sc_id, sizeof sc_id, "%.*s", (int)strcspn(b, "\n"), b);
        }
    } else if (r == 0) {
        printf("[%s empty]\n", name);
    } else {
        printf("[%s err=%s]\n", name, ename(err));
    }
    if (ms)
        fprintf(stderr, "%s ms=%llu\n", name, now_ms() - t0);
    free(b);
    return 0;
}

static int cmd_script(int argc, char **argv)
{
    static char raw[SC_LINE], line[SC_LINE];

    (void)argc;
    (void)argv;
    while (fgets(raw, sizeof raw, stdin)) {
        char *p = raw, *q = line, *cmd, *a1, *a2, *rest;
        size_t n = strlen(raw);

        while (n && (raw[n - 1] == '\n' || raw[n - 1] == '\r'))
            raw[--n] = 0;
        while (*p) {
            if (!strncmp(p, "%ID%", 4)) {
                q += sprintf(q, "%s", sc_id);
                p += 4;
            } else {
                *q++ = *p++;
            }
        }
        *q = 0;
        if (!line[0] || line[0] == '#')
            continue;
        cmd = strtok_r(line, " ", &rest);
        if (!strcmp(cmd, "echo")) {
            printf("%s\n", rest);
        } else if (!strcmp(cmd, "sleep")) {
            delay((unsigned)atoi(rest));
        } else if (!strcmp(cmd, "unlink")) {
            int r = unlink(rest);

            if (r)
                printf("[unlink err=%s]\n", ename(errno));
        } else if (!strcmp(cmd, "open") || !strcmp(cmd, "try")) {
            char *mode, *path;
            int fl = 0, fd, free_slot = -1;

            a1 = strtok_r(NULL, " ", &rest);
            mode = strtok_r(NULL, " ", &rest);
            path = rest;
            if (!a1 || !mode || !path)
                continue;
            int rd = strchr(mode, 'r') != NULL, wr = strchr(mode, 'w') != NULL;

            fl = rd && wr ? O_RDWR : wr ? O_WRONLY : O_RDONLY;
            if (strchr(mode, 'c')) fl |= O_CREAT;
            if (strchr(mode, 't')) fl |= O_TRUNC;
            fd = open(path, fl, 0666);
            if (fd < 0) {
                printf("[%s open err=%s]\n", a1, ename(errno));
                continue;
            }
            if (!strcmp(cmd, "try"))
                printf("[%s open ok]\n", a1);
            for (int i = 0; i < SC_MAXFD; i++)
                if (sc_fd[i].fd <= 0 && free_slot < 0)
                    free_slot = i;
            if (free_slot < 0) {
                printf("[%s err=TOOMANY]\n", a1);
                continue;
            }
            snprintf(sc_fd[free_slot].name, sizeof sc_fd[free_slot].name, "%s", a1);
            sc_fd[free_slot].fd = fd;
        } else if (!strcmp(cmd, "close")) {
            for (int i = 0; i < SC_MAXFD; i++)
                if (sc_fd[i].fd > 0 && !strcmp(sc_fd[i].name, rest)) {
                    close(sc_fd[i].fd);
                    sc_fd[i].fd = 0;
                }
        } else if (!strcmp(cmd, "read") || !strcmp(cmd, "readid")) {
            a1 = strtok_r(NULL, " ", &rest);
            a2 = strtok_r(NULL, " ", &rest);
            sc_read(a1, a2 ? atol(a2) : 65536, 0, !strcmp(cmd, "readid"));
        } else if (!strcmp(cmd, "readtmo")) {
            char *a3;

            a1 = strtok_r(NULL, " ", &rest);
            a2 = strtok_r(NULL, " ", &rest);
            a3 = strtok_r(NULL, " ", &rest);
            sc_read(a1, a3 ? atol(a3) : 65536, (unsigned)atoi(a2), 0);
        } else if (!strcmp(cmd, "write")) {
            int fd;
            long r;

            a1 = strtok_r(NULL, " ", &rest);
            fd = sc_find(a1);
            sc_unescape(rest);
            r = fd < 0 ? -1 : write(fd, rest, strlen(rest));
            if (r < 0)
                printf("[%s write err=%s]\n", a1, ename(fd < 0 ? EBADF : errno));
        } else {
            printf("[bad command %s]\n", cmd);
        }
        fflush(stdout);
    }
    return 0;
}

/* ---- limit helpers (tests/conformance/lim.sh) ---- */

/* mkmany PREFIX COUNT : create PREFIX0 .. PREFIX<COUNT-1>; stops at the first failure */
static int cmd_mkmany(int argc, char **argv)
{
    long n = atol(argv[1]), i;
    int err = 0;
    char p[512];
    unsigned long long t0 = now_ms();

    (void)argc;
    for (i = 0; i < n; i++) {
        snprintf(p, sizeof p, "%s%ld", argv[0], i);
        int fd = open(p, O_WRONLY | O_CREAT | O_EXCL, 0666);

        if (fd < 0) {
            err = errno;
            break;
        }
        close(fd);
    }
    printf("created=%ld\n", i);
    result(err ? -1 : 0, err, t0);
    return 0;
}

/* openmany PATH COUNT [wr] : open PATH COUNT times and keep every descriptor; stops at the first failure */
static int cmd_openmany(int argc, char **argv)
{
    long n = atol(argv[1]), i;
    int err = 0, fl = O_RDONLY;
    struct rlimit rl;
    unsigned long long t0 = now_ms();

    if (argc > 2 && !strcmp(argv[2], "wr"))
        fl = O_RDWR;
    if (getrlimit(RLIMIT_NOFILE, &rl) == 0) {
        rl.rlim_cur = rl.rlim_max;
        setrlimit(RLIMIT_NOFILE, &rl);
    }
    for (i = 0; i < n; i++) {
        int fd = open(argv[0], fl);

        if (fd < 0) {
            err = errno;
            break;
        }
    }
    printf("opened=%ld\n", i);
    result(err ? -1 : 0, err, t0);
    return 0;
}

/* bigval PATH NAME SIZE : one write() of "NAME::<SIZE bytes of x>" and a newline */
static int cmd_bigval(int argc, char **argv)
{
    size_t sz = (size_t)atol(argv[2]), nl = strlen(argv[1]);
    char *b = malloc(nl + 4 + sz);
    unsigned long long t0 = now_ms();
    int fd = open(argv[0], O_WRONLY | O_CREAT, 0666);
    long r;

    (void)argc;
    if (fd < 0) {
        result(-1, errno, t0);
        return 0;
    }
    memcpy(b, argv[1], nl);
    memcpy(b + nl, "::", 2);
    memset(b + nl + 2, 'x', sz);
    b[nl + 2 + sz] = '\n';
    r = write(fd, b, nl + 3 + sz);
    result(r, r < 0 ? errno : 0, t0);
    close(fd);
    free(b);
    return 0;
}

/* attrs PATH COUNT : one write() per attribute a0 .. a<COUNT-1>; stops at the first failure */
static int cmd_attrs(int argc, char **argv)
{
    long n = atol(argv[1]), i;
    int err = 0, fd = open(argv[0], O_WRONLY | O_CREAT, 0666);
    char b[64];
    unsigned long long t0 = now_ms();

    (void)argc;
    if (fd < 0) {
        result(-1, errno, t0);
        return 0;
    }
    for (i = 0; i < n; i++) {
        int l = snprintf(b, sizeof b, "a%ld::v\n", i);

        if (write(fd, b, (size_t)l) != l) {
            err = errno;
            break;
        }
    }
    printf("written=%ld\n", i);
    result(err ? -1 : 0, err, t0);
    return 0;
}

/* mkdir PATH */
static int cmd_mkdir(int argc, char **argv)
{
    unsigned long long t0 = now_ms();
    int r = mkdir(argv[0], 0777);

    (void)argc;
    result(r, r < 0 ? errno : 0, t0);
    return 0;
}

/* hold PATH [READ] : open PATH, print "HOLD <pid>", then block. With READ the descriptor is read
 * once first (so a ?wait read is held in steled), without it the descriptor just stays open and
 * unread (a delta subscriber whose queue fills). The test kills this process with SIGKILL. */
static int cmd_hold(int argc, char **argv)
{
    int fd = open(argv[0], O_RDONLY);
    char b[65536];

    if (fd < 0) {
        fprintf(stderr, "hold: %s\n", strerror(errno));
        return 1;
    }
    printf("HOLD %d\n", (int)getpid());
    fflush(stdout);
    if (argc > 1)
        while (read(fd, b, sizeof b) >= 0)
            ;
    for (;;)
        pause();
}

/* procinfo PID : the process manager's view of a process, as "fdcons=N private_kb=K threads=T" */
static int cmd_procinfo(int argc, char **argv)
{
    char path[64];
    procfs_info info;
    int fd;

    (void)argc;
    snprintf(path, sizeof path, "/proc/%s/as", argv[0]);
    fd = open(path, O_RDONLY);
    if (fd < 0 || devctl(fd, DCMD_PROC_INFO, &info, sizeof info, NULL) != 0) {
        fprintf(stderr, "procinfo %s: %s\n", argv[0], strerror(errno));
        return 1;
    }
    printf("fdcons=%d private_kb=%llu threads=%d\n", (int)info.num_fdcons,
           (unsigned long long)(info.private_mem / 1024), (int)info.num_threads);
    close(fd);
    return 0;
}

int main(int argc, char **argv)
{
    static const struct {
        const char *name;
        int (*fn)(int, char **);
        int min;
    } cmds[] = {
        {"read", cmd_read, 2},       {"readtmo", cmd_readtmo, 2}, {"blockmode", cmd_blockmode, 3},
        {"write", cmd_write, 1},     {"open", cmd_open, 1},       {"ftrunc", cmd_ftrunc, 1},
        {"seek", cmd_seek, 1},       {"ionotify", cmd_ionotify, 3}, {"poll", cmd_poll, 2},
        {"select", cmd_poll, 2},     {"indep", cmd_indep, 1},     {"eintr", cmd_eintr, 2},
        {"writeloop", cmd_writeloop, 3}, {"torn", cmd_torn, 2},   {"waitreader", cmd_waitreader, 3},
        {"script", cmd_script, 0}, {"mkmany", cmd_mkmany, 2}, {"openmany", cmd_openmany, 2}, {"bigval", cmd_bigval, 3},
        {"attrs", cmd_attrs, 2}, {"mkdir", cmd_mkdir, 1}, {"stat", cmd_stat, 1},       {"msgsize", cmd_msgsize, 3}, {"delrw", cmd_delrw, 1},       {"nread", cmd_nread, 1},
        {"hold", cmd_hold, 1}, {"procinfo", cmd_procinfo, 1},
    };

    setvbuf(stdout, NULL, _IOFBF, 1 << 16);
    if (argc >= 2)
        for (size_t i = 0; i < sizeof cmds / sizeof *cmds; i++)
            if (!strcmp(argv[1], cmds[i].name) && argc - 2 >= cmds[i].min) {
                int rc = cmds[i].fn(argc - 2, argv + 2);

                fflush(stdout);
                return rc;
            }
    fprintf(stderr, "usage: ppsprobe <command> args (see tests/conformance/ppsprobe.c)\n");
    return 2;
}
