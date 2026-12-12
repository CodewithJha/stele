/* SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "stele/events.h"

/* Sinks and the -e spec syntax (INSPECTOR-UI section 3.1). */

typedef struct udp_sink {
    int fd;
    struct sockaddr_storage addr;
    socklen_t alen;
} udp_sink_t;

static int udp_send(void *ctx, const char *data, size_t len)
{
    udp_sink_t *u = ctx;
    ssize_t r = sendto(u->fd, data, len, MSG_DONTWAIT, (struct sockaddr *)&u->addr, u->alen);

    return r == (ssize_t)len ? 0 : (errno ? errno : EIO);
}

static void udp_close(void *ctx)
{
    udp_sink_t *u = ctx;

    close(u->fd);
    free(u);
}

int stele_ev_sink_udp(const char *host, unsigned port, stele_ev_sink_t *out)
{
    struct addrinfo hints, *res = NULL;
    char ps[16];
    udp_sink_t *u;
    int rc;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    snprintf(ps, sizeof ps, "%u", port);
    rc = getaddrinfo(host, ps, &hints, &res);
    if (rc != 0 || !res)
        return EHOSTUNREACH;
    u = calloc(1, sizeof *u);
    if (!u) {
        freeaddrinfo(res);
        return ENOMEM;
    }
    memcpy(&u->addr, res->ai_addr, res->ai_addrlen);
    u->alen = res->ai_addrlen;
    u->fd = socket(res->ai_family, SOCK_DGRAM, 0);
    freeaddrinfo(res);
    if (u->fd < 0) {
        rc = errno;
        free(u);
        return rc;
    }
    out->ctx = u;
    out->send = udp_send;
    out->close = udp_close;
    return 0;
}

typedef struct file_sink {
    FILE *f;
    int is_stdout;
} file_sink_t;

static int file_send(void *ctx, const char *data, size_t len)
{
    file_sink_t *s = ctx;

    if (fwrite(data, 1, len, s->f) != len || fputc('\n', s->f) == EOF || fflush(s->f) != 0)
        return errno ? errno : EIO;
    return 0;
}

static void file_close(void *ctx)
{
    file_sink_t *s = ctx;

    if (s->is_stdout)
        fflush(s->f);
    else
        fclose(s->f);
    free(s);
}

int stele_ev_sink_file(const char *path, stele_ev_sink_t *out)
{
    file_sink_t *s = calloc(1, sizeof *s);

    if (!s)
        return ENOMEM;
    if (strcmp(path, "-") == 0) {
        s->f = stdout;
        s->is_stdout = 1;
    } else {
        s->f = fopen(path, "w");
        if (!s->f) {
            int e = errno;
            free(s);
            return e;
        }
    }
    out->ctx = s;
    out->send = file_send;
    out->close = file_close;
    return 0;
}

static void set_err(char *err, size_t cap, const char *msg)
{
    if (err && cap)
        snprintf(err, cap, "%s", msg);
}

int stele_ev_spec_parse(const char *text, stele_ev_spec_t *out, char *err, size_t errcap)
{
    char buf[800];
    size_t n;
    const char *nv = ",novalues";

    memset(out, 0, sizeof *out);
    if (!text || !*text) {
        set_err(err, errcap, "empty event spec");
        return -1;
    }
    if (strlen(text) >= sizeof buf) {
        set_err(err, errcap, "event spec too long");
        return -1;
    }
    strcpy(buf, text);
    n = strlen(buf);
    if (n >= strlen(nv) && strcmp(buf + n - strlen(nv), nv) == 0) {
        out->novalues = 1;
        buf[n - strlen(nv)] = '\0';
    }
    if (strcmp(buf, "-") == 0) {
        out->kind = STELE_EVSPEC_FILE;
        strcpy(out->path, "-");
        return 0;
    }
    if (strncmp(buf, "file:", 5) == 0) {
        if (!buf[5] || strlen(buf + 5) >= sizeof out->path) {
            set_err(err, errcap, "file: needs a path (and not a very long one)");
            return -1;
        }
        out->kind = STELE_EVSPEC_FILE;
        strcpy(out->path, buf + 5);
        return 0;
    }
    if (strncmp(buf, "udp:", 4) == 0) {
        char *colon = strrchr(buf + 4, ':');
        char *end;
        long port;

        if (!colon || colon == buf + 4 || !colon[1]) {
            set_err(err, errcap, "udp spec must be udp:<host>:<port>");
            return -1;
        }
        port = strtol(colon + 1, &end, 10);
        if (*end || port < 1 || port > 65535) {
            set_err(err, errcap, "udp port must be 1 to 65535");
            return -1;
        }
        if ((size_t)(colon - (buf + 4)) >= sizeof out->host) {
            set_err(err, errcap, "udp host name too long");
            return -1;
        }
        memcpy(out->host, buf + 4, (size_t)(colon - (buf + 4)));
        out->port = (unsigned)port;
        out->kind = STELE_EVSPEC_UDP;
        return 0;
    }
    if (strncmp(buf, "serial:", 7) == 0)
        set_err(err, errcap, "serial event streams are not implemented in this build");
    else
        set_err(err, errcap, "event spec must be udp:<host>:<port>, file:<path> or -");
    return -1;
}

int stele_ev_spec_open(const stele_ev_spec_t *spec, stele_ev_sink_t *out)
{
    switch (spec->kind) {
    case STELE_EVSPEC_UDP:
        return stele_ev_sink_udp(spec->host, spec->port, out);
    case STELE_EVSPEC_FILE:
        return stele_ev_sink_file(spec->path, out);
    default:
        return EINVAL;
    }
}
