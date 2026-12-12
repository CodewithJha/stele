/* SPDX-License-Identifier: Apache-2.0 */
/* stele-bridge command line (docs/BRIDGES.md section 2). */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <unistd.h>

#include "bridge.h"
#include "config.h"
#include "stele/events.h"

#define DEFAULT_CONF "/etc/stele/bridge.conf"

static volatile sig_atomic_t g_stop;
static int g_verbose;
static int g_syslog;
static stele_ev_t *g_ev;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

static void log_fn(void *user, int level, const char *msg)
{
    (void)user;
    if (level > g_verbose)
        return;
    if (g_syslog)
        syslog(level == 0 ? LOG_NOTICE : LOG_INFO, "%s", msg);
    else {
        FILE *f = level == 0 && strncmp(msg, "would publish", 13) == 0 ? stdout : stderr;

        fprintf(f, "stele-bridge: %s\n", msg);
        fflush(f);
    }
}

static void event_fn(void *user, const sb_event_t *ev)
{
    char line[512];

    sb_event_emit(user, ev);
    if (ev->kind == SB_EV_BR && g_verbose >= 1) {
        snprintf(line, sizeof line,
                 "br link=%s state=%s published=%llu acked=%llu inflight=%llu inbound=%llu rejected=%llu "
                 "reconnects=%llu purges=%llu%s%s",
                 ev->link, ev->state, (unsigned long long)ev->published, (unsigned long long)ev->acked,
                 (unsigned long long)ev->inflight, (unsigned long long)ev->inbound,
                 (unsigned long long)ev->rejected, (unsigned long long)ev->reconnects,
                 (unsigned long long)ev->purges, ev->last_error ? " error=" : "",
                 ev->last_error ? ev->last_error : "");
        log_fn(NULL, 1, line);
    } else if (ev->kind == SB_EV_MAP && g_verbose >= 2) {
        snprintf(line, sizeof line, "map %s %s -> %s", ev->path, ev->attr, ev->topic);
        log_fn(NULL, 2, line);
    }
}

static void usage(void)
{
    fputs("usage: stele-bridge [-c file] [-e spec] [-n] [-D] [-v]...\n"
          "  -c file   configuration file (default " DEFAULT_CONF ")\n"
          "  -e spec   event stream, udp:host:port, file:path or - (stdout), each with\n"
          "            an optional ,novalues; serial:dev:baud is parsed but not implemented\n"
          "  -n        dry run: log what would be published, connect to nothing\n"
          "  -D        stay in the foreground\n"
          "  -v        more logging (repeat for more)\n",
          stderr);
}

static int daemonize(void)
{
    pid_t pid = fork();
    int fd;

    if (pid < 0)
        return -1;
    if (pid > 0)
        _exit(0);
    if (setsid() < 0)
        return -1;
    if (chdir("/") != 0)
        return -1;
    fd = open("/dev/null", O_RDWR);
    if (fd >= 0) {
        dup2(fd, 0);
        dup2(fd, 1);
        dup2(fd, 2);
        if (fd > 2)
            close(fd);
    }
    return 0;
}

int main(int argc, char **argv)
{
    static sb_config_t cfg;
    static char pw[4096];
    const char *conf = DEFAULT_CONF, *espec = NULL;
    int dry = 0, fg = 0, opt;
    char err[300];
    size_t pwlen = 0;
    sb_bridge_opts_t o;
    sb_bridge_t *b;
    struct sigaction sa;

    while ((opt = getopt(argc, argv, "c:e:nDv")) != -1) {
        switch (opt) {
        case 'c':
            conf = optarg;
            break;
        case 'e':
            espec = optarg;
            break;
        case 'n':
            dry = 1;
            break;
        case 'D':
            fg = 1;
            break;
        case 'v':
            g_verbose++;
            break;
        default:
            usage();
            return 2;
        }
    }
    if (optind != argc) {
        usage();
        return 2;
    }
    sb_cfg_init(&cfg);
    if (sb_cfg_load(&cfg, conf, err, sizeof err) != 0) {
        fprintf(stderr, "stele-bridge: %s: %s\n", conf, err);
        return 1;
    }
    if (espec) {
        if (sb_events_parse(espec, &cfg.events, err, sizeof err) != 0) {
            fprintf(stderr, "stele-bridge: -e: %s\n", err);
            return 1;
        }
        snprintf(cfg.events_text, sizeof cfg.events_text, "%s", espec);
    }
    if (sb_cfg_finish(&cfg, dry, err, sizeof err) != 0) {
        fprintf(stderr, "stele-bridge: %s: %s\n", conf, err);
        return 1;
    }
    if (!dry && cfg.mqtt_enabled && cfg.password_file[0] &&
        sb_cfg_read_password(&cfg, pw, sizeof pw, &pwlen, err, sizeof err) != 0) {
        fprintf(stderr, "stele-bridge: %s\n", err);
        return 1;
    }
    if (!cfg.mqtt_enabled && !cfg.qpp_enabled && !dry) {
        fprintf(stderr, "stele-bridge: nothing to do: [mqtt] and [qpp] are both disabled\n");
        return 1;
    }

    if (cfg.events_text[0]) {
        stele_ev_spec_t spec;
        stele_ev_sink_t sink;
        stele_ev_opts_t eo;
        char src[80];
        int rc;

        if (stele_ev_spec_parse(cfg.events_text, &spec, err, sizeof err) != 0) {
            fprintf(stderr, "stele-bridge: events: %s\n", err);
            return 1;
        }
        snprintf(src, sizeof src, "%s/bridge", cfg.label);
        memset(&eo, 0, sizeof eo);
        eo.src = src;
        eo.mount = cfg.mount;
        eo.novalues = spec.novalues;
        g_ev = stele_ev_new(&eo);
        rc = g_ev ? stele_ev_spec_open(&spec, &sink) : ENOMEM;
        if (rc == 0)
            rc = stele_ev_add_sink(g_ev, &sink, 1);
        if (rc != 0) {
            fprintf(stderr, "stele-bridge: events: %s\n", strerror(rc));
            return 1;
        }
    }

    memset(&o, 0, sizeof o);
    o.cfg = &cfg;
    o.pps = sb_pps_posix();
    o.net = sb_net_tcp();
    o.qpp = sb_qpp_posix();
    o.on_event = event_fn;
    o.event_user = g_ev;
    o.log = log_fn;
    o.dry_run = dry;
    o.password = pwlen ? pw : NULL;
    o.password_len = pwlen;

    /* A dry run reports on stdout, so it never detaches. */
    if (!fg && !dry) {
        if (daemonize() != 0) {
            fprintf(stderr, "stele-bridge: cannot detach: %s\n", strerror(errno));
            return 1;
        }
        openlog("stele-bridge", LOG_PID, LOG_DAEMON);
        g_syslog = 1;
    }
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sa.sa_handler = SIG_IGN;
    sigaction(SIGPIPE, &sa, NULL);

    b = sb_bridge_new(&o);
    if (!b) {
        log_fn(NULL, 0, "cannot start: out of memory");
        return 1;
    }
    while (!g_stop) {
        struct pollfd pf[34];
        int fds[32];
        size_t n = 0, nf, i;
        int nfd, ms;

        sb_bridge_step(b);
        if (g_stop)
            break;
        nfd = sb_bridge_net_fd(b);
        ms = sb_bridge_wait_ms(b);
        if (nfd >= 0) {
            pf[n].fd = nfd;
            pf[n].events = (short)(POLLIN | (sb_bridge_want_write(b) ? POLLOUT : 0));
            pf[n].revents = 0;
            n++;
        }
        nf = sb_bridge_pps_fds(b, fds, 32);
        for (i = 0; i < nf; i++) {
            pf[n].fd = fds[i];
            pf[n].events = POLLIN;
            pf[n].revents = 0;
            n++;
        }
        if (ms < 0 || ms > 1000)
            ms = 1000;
        if (poll(pf, (nfds_t)n, ms) < 0 && errno != EINTR) {
            log_fn(NULL, 0, "poll failed");
            break;
        }
    }
    sb_bridge_stop(b);
    sb_bridge_free(b);
    stele_ev_free(g_ev);
    return 0;
}
