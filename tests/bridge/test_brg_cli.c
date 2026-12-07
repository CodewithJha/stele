/* T-BRG-031: the stele-bridge program itself: command line, real TCP, POSIX
 * PPS access against plain files in a temporary directory. The POSIX PPS
 * implementation is written for QNX /pps and has not been run there. */
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "../tap.h"
#include "mqtt.h"
#include "stele/util.h"

static const char *bin;
static char tmp[256];

static void put_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

static void write_conf(const char *path, int port)
{
    char b[1024];
    snprintf(b, sizeof b,
             "[bridge]\nmount = %s\nlabel = cli\n[export]\npath = %s/hvac/**\n"
             "[mqtt]\nbroker = 127.0.0.1:%d\nkeepalive = 5\n",
             tmp, tmp, port);
    put_file(path, b);
}

static pid_t spawn(const char *const *argv, int *out_fd)
{
    int p[2] = {-1, -1};
    pid_t pid;

    if (out_fd && pipe(p) != 0)
        return -1;
    pid = fork();
    if (pid == 0) {
        int nul = open("/dev/null", O_RDWR);
        dup2(nul, 0);
        dup2(out_fd ? p[1] : nul, 1);
        dup2(nul, 2);
        execv(bin, (char *const *)argv);
        _exit(127);
    }
    if (out_fd) {
        close(p[1]);
        *out_fd = p[0];
    }
    return pid;
}

static int wait_exit(pid_t pid, int ms)
{
    for (int i = 0; i < ms / 10; i++) {
        int st;
        pid_t r = waitpid(pid, &st, WNOHANG);
        if (r == pid)
            return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
        struct timespec ts = {0, 10 * 1000 * 1000};
        nanosleep(&ts, NULL);
    }
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    return -1;
}

static int run_status(const char *a1, const char *a2, const char *a3)
{
    const char *argv[6] = {bin, a1, a2, a3, NULL, NULL};
    pid_t pid = spawn(argv, NULL);
    return wait_exit(pid, 5000);
}

static void test_options(const char *conf)
{
    char badconf[300];

    T_BEGIN("T-BRG-031", "command line: bad option, missing file, bad config and bad -e are refused");
    CHECK_EQ(run_status("-x", NULL, NULL), 2);
    CHECK_EQ(run_status("-c", "/nonexistent/bridge.conf", "-D"), 1);
    snprintf(badconf, sizeof badconf, "%s/bad.conf", tmp);
    put_file(badconf, "[mqtt]\nqos = 7\n");
    CHECK_EQ(run_status("-c", badconf, "-D"), 1);
    {
        const char *argv[] = {bin, "-c", conf, "-e", "carrier:pigeon", "-D", NULL};
        CHECK_EQ(wait_exit(spawn(argv, NULL), 5000), 1);
    }
    T_END();
}

static void test_dry(const char *conf)
{
    int fd = -1;
    char buf[4096];
    size_t n = 0;

    T_BEGIN("T-BRG-031", "dry run (-n) reads PPS files and logs what it would publish, connecting to nothing");
    const char *argv[] = {bin, "-c", conf, "-n", "-D", NULL};
    pid_t pid = spawn(argv, &fd);
    CHECK(pid > 0);
    for (int i = 0; i < 100 && n < sizeof buf - 1; i++) {
        struct pollfd p = {.fd = fd, .events = POLLIN};
        if (poll(&p, 1, 100) > 0) {
            ssize_t r = read(fd, buf + n, sizeof buf - 1 - n);
            if (r > 0)
                n += (size_t)r;
        }
        buf[n] = '\0';
        if (strstr(buf, "temp_c"))
            break;
    }
    kill(pid, SIGTERM);
    CHECK_EQ(wait_exit(pid, 5000), 0);
    close(fd);
    CHECK(strstr(buf, "would publish") != NULL);
    CHECK(strstr(buf, "stele/cli/state/hvac/status/temp_c") != NULL);
    CHECK(strstr(buf, "22.0") != NULL);
    T_END();
}

typedef struct peer {
    int fd;
    stele_sbuf_t in;
    int connect_seen, pub_seen, offline_seen, disconnect_seen, online_seen;
} peer_t;

static void pump(peer_t *p, int ms)
{
    struct pollfd pf = {.fd = p->fd, .events = POLLIN};

    if (poll(&pf, 1, ms) <= 0)
        return;
    char tmpb[4096];
    ssize_t r = read(p->fd, tmpb, sizeof tmpb);
    if (r <= 0) {
        p->fd = -1;
        return;
    }
    stele_sbuf_append(&p->in, tmpb, (size_t)r);
    size_t off = 0;
    while (off < p->in.len) {
        sb_mqtt_pkt_t pk;
        size_t used = 0;
        if (sb_mqtt_decode((const uint8_t *)p->in.p + off, p->in.len - off, SB_MQTT_MAX_PACKET,
                           &pk, &used) != SB_MQ_OK)
            break;
        off += used;
        stele_sbuf_t o;
        stele_sbuf_init(&o);
        if (pk.type == SB_MQ_CONNECT) {
            p->connect_seen = 1;
            sb_mqtt_put_connack(&o, 0, 0);
        } else if (pk.type == SB_MQ_PUBLISH) {
            if (pk.topic_len == strlen("stele/cli/state/hvac/status/temp_c") &&
                memcmp(pk.topic, "stele/cli/state/hvac/status/temp_c", pk.topic_len) == 0 &&
                pk.payload_len == 4 && memcmp(pk.payload, "22.0", 4) == 0 && pk.retain)
                p->pub_seen = 1;
            if (pk.payload_len == 6 && memcmp(pk.payload, "online", 6) == 0)
                p->online_seen = 1;
            if (pk.payload_len == 7 && memcmp(pk.payload, "offline", 7) == 0)
                p->offline_seen = 1;
            if (pk.qos == 1)
                sb_mqtt_put_puback(&o, pk.id);
        } else if (pk.type == SB_MQ_DISCONNECT) {
            p->disconnect_seen = 1;
        } else if (pk.type == SB_MQ_PINGREQ) {
            sb_mqtt_put_pingresp(&o);
        }
        if (o.len && write(p->fd, o.p, o.len) < 0)
            p->fd = -1;
        stele_sbuf_free(&o);
    }
    if (off) {
        memmove(p->in.p, p->in.p + off, p->in.len - off);
        p->in.len -= off;
    }
}

static void test_tcp(void)
{
    char conf[300];
    struct sockaddr_in sa;
    socklen_t sl = sizeof sa;
    int ls = socket(AF_INET, SOCK_STREAM, 0), one = 1;

    T_BEGIN("T-BRG-031", "stele-bridge over real TCP: CONNECT, retained publish from a PPS file, orderly stop");
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    CHECK(bind(ls, (struct sockaddr *)&sa, sizeof sa) == 0);
    CHECK(listen(ls, 1) == 0);
    getsockname(ls, (struct sockaddr *)&sa, &sl);
    snprintf(conf, sizeof conf, "%s/tcp.conf", tmp);
    write_conf(conf, ntohs(sa.sin_port));
    const char *argv[] = {bin, "-c", conf, "-D", NULL};
    pid_t pid = spawn(argv, NULL);
    peer_t p;
    memset(&p, 0, sizeof p);
    stele_sbuf_init(&p.in);
    struct pollfd pf = {.fd = ls, .events = POLLIN};
    if (poll(&pf, 1, 5000) > 0)
        p.fd = accept(ls, NULL, NULL);
    else
        p.fd = -1;
    CHECK(p.fd >= 0);
    for (int i = 0; i < 100 && p.fd >= 0 && !(p.pub_seen && p.online_seen); i++)
        pump(&p, 100);
    CHECK(p.connect_seen);
    CHECK(p.online_seen);
    CHECK(p.pub_seen);
    kill(pid, SIGTERM);
    for (int i = 0; i < 50 && p.fd >= 0 && !p.disconnect_seen; i++)
        pump(&p, 100);
    CHECK(p.offline_seen);
    CHECK(p.disconnect_seen);
    CHECK_EQ(wait_exit(pid, 5000), 0);
    stele_sbuf_free(&p.in);
    if (p.fd >= 0)
        close(p.fd);
    close(ls);
    T_END();
}

static void test_mosquitto(void)
{
    if (system("command -v mosquitto >/dev/null 2>&1 && command -v mosquitto_sub >/dev/null 2>&1") != 0) {
        T_SKIP("T-BRG-032", "smoke test against a real mosquitto broker", "mosquitto is not installed");
        return;
    }
    T_BEGIN("T-BRG-032", "smoke test against a real mosquitto broker");
    char cmd[600];
    snprintf(cmd, sizeof cmd, "sh tests/bridge/mosquitto_smoke.sh '%s' '%s' >&2", bin, tmp);
    CHECK_EQ(system(cmd), 0);
    T_END();
}

int main(void)
{
    TAP_START("test_brg_cli");
    bin = getenv("STELE_BRIDGE_BIN");
    if (!bin || !*bin) {
        T_SKIP("T-BRG-031", "stele-bridge program tests", "STELE_BRIDGE_BIN is not set (run through make test)");
        T_SKIP("T-BRG-032", "smoke test against a real mosquitto broker", "STELE_BRIDGE_BIN is not set");
        return tap_finish();
    }
    const char *base = getenv("TMPDIR");
    snprintf(tmp, sizeof tmp, "%s/stele-brg-XXXXXX", base && *base ? base : "/tmp");
    if (!mkdtemp(tmp)) {
        perror("mkdtemp");
        return 1;
    }
    char path[400], conf[400];
    snprintf(path, sizeof path, "%s/hvac", tmp);
    mkdir(path, 0755);
    snprintf(path, sizeof path, "%s/hvac/.all?delta", tmp);
    put_file(path, "");
    snprintf(path, sizeof path, "%s/hvac/status", tmp);
    put_file(path, "@status\ntemp_c:n:22.0\n");   /* what a read of /pps/hvac/status returns */
    snprintf(conf, sizeof conf, "%s/dry.conf", tmp);
    write_conf(conf, 1883);
    signal(SIGPIPE, SIG_IGN);
    test_options(conf);
    test_dry(conf);
    test_tcp();
    test_mosquitto();
    {
        char cmd[400];
        snprintf(cmd, sizeof cmd, "rm -rf '%s'", tmp);
        if (system(cmd) != 0)
            printf("# could not remove %s\n", tmp);
    }
    return tap_finish();
}
