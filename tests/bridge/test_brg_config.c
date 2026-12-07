/* T-BRG-009 (config half), T-BRG-012 to T-BRG-014: configuration parser. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../tap.h"
#include "config.h"

static sb_config_t cfg;
static char err[256];

static int parse(const char *text)
{
    sb_cfg_init(&cfg);
    err[0] = '\0';
    return sb_cfg_parse(&cfg, text, strlen(text), err, sizeof err);
}

static int bad(const char *text, const char *needle)
{
    int rc = parse(text);
    if (rc == 0) {
        printf("# accepted but should be rejected: %s\n", text);
        return 0;
    }
    if (needle && !strstr(err, needle)) {
        printf("# error '%s' lacks '%s'\n", err, needle);
        return 0;
    }
    return 1;
}

static const char *const full_ok =
    "# comment\n"
    "[bridge]\n"
    "mount = /pps\n"
    "label = qemu1\n"
    "events = udp:10.0.2.2:5599\n"
    "\n"
    "[export]\n"
    "path = /pps/demo/hvac/**\n"
    "path = /pps/demo/media\n"
    "\n"
    "[mqtt]\n"
    "enabled = yes\n"
    "broker = 10.0.2.2:1883\n"
    "client_id = stele-qemu1\n"
    "prefix = stele/qemu1\n"
    "qos = 0\n"
    "retain = no\n"
    "payload = json\n"
    "object_topics = yes\n"
    "keepalive = 60\n"
    "username = bob\n"
    "password_file =\n"
    "\n"
    "[inbound]\n"
    "allow = /pps/demo/ctl/hvac enc=n\n"
    "allow = /pps/demo/ctl2/**\n"
    "\n"
    "[qpp]\n"
    "enabled = no\n"
    "root = /dev/qpp/x\n";

static void test_valid(void)
{
    T_BEGIN("T-BRG-012", "config: every key of BRIDGES section 5 is parsed");
    CHECK_EQ(parse(full_ok), 0);
    CHECK_STR(err, "");
    CHECK_STR(cfg.label, "qemu1");
    CHECK_EQ(cfg.events.kind, SB_EVENTS_UDP);
    CHECK_STR(cfg.events.host, "10.0.2.2");
    CHECK_EQ(cfg.events.port, 5599);
    CHECK_EQ(cfg.nexports, 2);
    CHECK(cfg.exports[0].subtree && !cfg.exports[1].subtree);
    CHECK_STR(cfg.exports[0].rel, "demo/hvac");
    CHECK_STR(cfg.exports[1].rel, "demo/media");
    CHECK_STR(cfg.broker_host, "10.0.2.2");
    CHECK_EQ(cfg.broker_port, 1883);
    CHECK_EQ(cfg.qos, 0);
    CHECK_EQ(cfg.retain, 0);
    CHECK_EQ(cfg.json, 1);
    CHECK_EQ(cfg.object_topics, 1);
    CHECK_EQ(cfg.keepalive, 60);
    CHECK_STR(cfg.username, "bob");
    CHECK_EQ(cfg.nallow, 2);
    CHECK_STR(cfg.allow[0].enc, "n");
    CHECK_STR(cfg.allow[1].enc, "");
    CHECK(cfg.allow[1].subtree);
    CHECK_EQ(cfg.qpp_enabled, 0);
    CHECK_STR(cfg.qpp_root, "/dev/qpp/x");
    CHECK_EQ(sb_cfg_finish(&cfg, 0, err, sizeof err), 0);
    T_END();

    T_BEGIN("T-BRG-012", "config: defaults of BRIDGES section 5");
    CHECK_EQ(parse("[bridge]\nlabel = lab\n[mqtt]\nbroker = h:1\n"), 0);
    CHECK_EQ(sb_cfg_finish(&cfg, 0, err, sizeof err), 0);
    CHECK_STR(cfg.mount, "/pps");
    CHECK_STR(cfg.client_id, "stele-lab");
    CHECK_STR(cfg.prefix, "stele/lab");
    CHECK_EQ(cfg.qos, 1);
    CHECK_EQ(cfg.retain, 1);
    CHECK_EQ(cfg.json, 0);
    CHECK_EQ(cfg.object_topics, 0);
    CHECK_EQ(cfg.keepalive, 30);
    CHECK_EQ(cfg.mqtt_enabled, 1);
    CHECK_EQ(cfg.nexports, 0);
    CHECK_EQ(cfg.nallow, 0);
    CHECK_EQ(cfg.qpp_enabled, 0);
    CHECK_STR(cfg.qpp_root, "/dev/qpp/stele");
    /* no label given: the host name (or "stele") is used and gives a legal client id */
    CHECK_EQ(parse("[mqtt]\nbroker = h:1\n"), 0);
    CHECK_EQ(sb_cfg_finish(&cfg, 0, err, sizeof err), 0);
    CHECK(strlen(cfg.client_id) <= SB_CLIENT_ID_MAX);
    T_END();

    T_BEGIN("T-BRG-012", "config: broker is required unless dry run or MQTT disabled");
    CHECK_EQ(parse("[bridge]\nlabel = a\n"), 0);
    CHECK_EQ(sb_cfg_finish(&cfg, 0, err, sizeof err), -1);
    CHECK(strstr(err, "broker") != NULL);
    CHECK_EQ(sb_cfg_finish(&cfg, 1, err, sizeof err), 0);
    CHECK_EQ(parse("[bridge]\nlabel = a\n[mqtt]\nenabled = no\n"), 0);
    CHECK_EQ(sb_cfg_finish(&cfg, 0, err, sizeof err), 0);
    CHECK_EQ(parse("[bridge]\nlabel = averyveryverylongbridgelabel\n[mqtt]\nbroker=h:1\n"), 0);
    CHECK_EQ(sb_cfg_finish(&cfg, 0, err, sizeof err), 0);    /* default client id is cut */
    CHECK_STR(cfg.client_id, "stele-averyveryverylong");
    CHECK_EQ(strlen(cfg.client_id), SB_CLIENT_ID_MAX);
    CHECK_EQ(parse("[mqtt]\npassword_file = /x\nbroker = h:1\n"), 0);
    CHECK_EQ(sb_cfg_finish(&cfg, 0, err, sizeof err), -1);   /* password without user */
    T_END();
}

static void test_invalid(void)
{
    T_BEGIN("T-BRG-012", "config: errors name the line");
    CHECK(bad("[bridge]\nlabel = a\nbogus = 1\n", "line 3: unknown key 'bogus'"));
    CHECK(bad("[bridge]\n\n\n[nope]\n", "line 4: unknown section"));
    CHECK(bad("label = a\n", "line 1: key outside"));
    CHECK(bad("[bridge]\nlabel\n", "line 2: expected"));
    CHECK(bad("[bridge\n", "line 1: malformed section"));
    CHECK(bad("[mqtt]\nqos = 1\nqos = 0\n", "line 3: duplicate"));
    CHECK(bad("[mqtt]\nqos = 2\n", "line 2: invalid value for 'qos'"));
    CHECK(bad("[mqtt]\nqos = x\n", "line 2"));
    CHECK(bad("[mqtt]\nkeepalive = 4\n", "line 2"));
    CHECK(bad("[mqtt]\nkeepalive = 601\n", "line 2"));
    CHECK(bad("[mqtt]\npayload = xml\n", "line 2"));
    CHECK(bad("[mqtt]\nretain = maybe\n", "line 2"));
    CHECK(bad("[mqtt]\nclient_id = 123456789012345678901234\n", "line 2: client_id"));
    CHECK(bad("[mqtt]\nclient_id = a b\n", "line 2"));
    CHECK(bad("[mqtt]\nprefix = a/+/b\n", "line 2"));
    CHECK(bad("[mqtt]\nprefix = /a\n", "line 2"));
    CHECK(bad("[mqtt]\nprefix = a//b\n", "line 2"));
    CHECK(bad("[mqtt]\nbroker = host\n", "line 2"));
    CHECK(bad("[mqtt]\nbroker = host:0\n", "line 2"));
    CHECK(bad("[mqtt]\nbroker = host:70000\n", "line 2"));
    CHECK(bad("[mqtt]\nbroker = :1883\n", "line 2"));
    CHECK(bad("[bridge]\nevents = tcp:h:1\n", "line 2: events"));
    CHECK(bad("[bridge]\nlabel = a b\n", "line 2"));
    CHECK(bad("[qpp]\nenabled = yes\n", "line 2: the QPP mirror is not implemented"));
    CHECK(bad("[export]\npath = /etc/x\n", "line 2: export path"));
    CHECK(bad("[export]\npath = /pps/a/../b\n", "line 2"));
    CHECK(bad("[export]\npath = /pps/a/\n", "line 2"));
    CHECK(bad("[export]\npath = /pps/a//b\n", "line 2"));
    CHECK(bad("[export]\npath = /ppsx/a\n", "line 2"));
    CHECK(bad("[export]\npath = /pps/a/b/c/d/e/f/g/h/i/j/k/l/m/n/o/p/q\n", "too deep"));
    CHECK(bad("[export]\npath =\n", "line 2"));
    CHECK(bad("[inbound]\nallow = /pps/a/b foo=1\n", "line 2: unknown inbound option"));
    CHECK(bad("[inbound]\nallow = /pps/a/b enc=BAD!\n", "line 2: invalid encoding"));
    CHECK(bad("[inbound]\nallow = /pps\n", "line 2"));
    CHECK(bad("[inbound]\nallow = /other/x\n", "line 2"));
    CHECK(bad("[bridge]\nmount = pps\n", "line 2"));
    {
        char longl[SB_CFG_LINE_MAX + 50];
        memset(longl, 'a', sizeof longl);
        memcpy(longl, "[bridge]\nlabel=", 15);
        longl[sizeof longl - 1] = '\0';
        CHECK_EQ(parse(longl), -1);
        CHECK(strstr(err, "too long") != NULL);
    }
    CHECK_EQ(sb_cfg_parse(&cfg, "[bridge]\0\n", 11, err, sizeof err), -1);
    {
        sb_config_t *c2 = malloc(sizeof *c2);
        sb_cfg_init(c2);
        CHECK_EQ(sb_cfg_parse(c2, "", SB_CFG_FILE_MAX + 1, err, sizeof err), -1);
        free(c2);
    }
    {
        char many[SB_CFG_MAX_PATHS * 40 + 100];
        size_t n = (size_t)snprintf(many, sizeof many, "[export]\n");
        for (int i = 0; i < SB_CFG_MAX_PATHS + 1; i++)
            n += (size_t)snprintf(many + n, sizeof many - n, "path = /pps/d%d\n", i);
        CHECK(bad(many, "too many"));
    }
    T_END();
}

static void test_overlap(void)
{
    T_BEGIN("T-BRG-009", "config loader rejects an inbound path that overlaps an exported path");
    /* rejected */
    CHECK(bad("[export]\npath = /pps/demo/hvac/**\n[inbound]\nallow = /pps/demo/hvac/control enc=n\n",
              "line 4: inbound path '/pps/demo/hvac/control' overlaps exported path '/pps/demo/hvac/**'"));
    CHECK(bad("[inbound]\nallow = /pps/a/ctl\n[export]\npath = /pps/a\n", "line 2"));  /* order does not matter */
    CHECK(bad("[export]\npath = /pps/a/**\n[inbound]\nallow = /pps/a/b/c/ctl\n", "overlaps"));
    CHECK(bad("[export]\npath = /pps/a/b\n[inbound]\nallow = /pps/a/**\n", "overlaps"));
    CHECK(bad("[export]\npath = /pps/a/b/c\n[inbound]\nallow = /pps/a/**\n", "overlaps"));
    CHECK(bad("[export]\npath = /pps/a/b/**\n[inbound]\nallow = /pps/a/**\n", "overlaps"));
    CHECK(bad("[export]\npath = /pps/a/**\n[inbound]\nallow = /pps/a/b/**\n", "overlaps"));
    CHECK(bad("[export]\npath = /pps/**\n[inbound]\nallow = /pps/z/x\n", "overlaps"));
    CHECK(bad("[export]\npath = /pps\n[inbound]\nallow = /pps/x\n", "overlaps"));
    CHECK(bad("[export]\npath = /pps/a/**\n[inbound]\nallow = /pps/**\n", "overlaps"));
    /* accepted */
    CHECK_EQ(parse("[export]\npath = /pps/a\n[inbound]\nallow = /pps/a/sub/ctl\n"), 0);   /* exact dir, deeper */
    CHECK_EQ(parse("[export]\npath = /pps/a/b\n[inbound]\nallow = /pps/a/ctl\n"), 0);     /* parent, not child */
    CHECK_EQ(parse("[export]\npath = /pps/a/**\n[inbound]\nallow = /pps/b/ctl\n"), 0);
    CHECK_EQ(parse("[export]\npath = /pps/a/**\n[inbound]\nallow = /pps/ab/ctl\n"), 0);   /* prefix of a name only */
    CHECK_EQ(parse("[export]\npath = /pps/ab\n[inbound]\nallow = /pps/a/**\n"), 0);
    CHECK_EQ(parse("[export]\npath = /pps/x/**\n[inbound]\nallow = /pps/y/**\n"), 0);
    CHECK_EQ(parse("[inbound]\nallow = /pps/a/ctl\n"), 0);                                  /* nothing exported */
    CHECK_EQ(parse("[export]\npath = /pps/a/**\n"), 0);
    T_END();

    T_BEGIN("T-BRG-012", "inbound allowlist matches an object exactly or below a subtree");
    CHECK_EQ(parse("[inbound]\nallow = /pps/d/ctl enc=n\nallow = /pps/e/**\n"), 0);
    CHECK_EQ(sb_inbound_match(&cfg, "/pps/d/ctl"), 0);
    CHECK_EQ(sb_inbound_match(&cfg, "/pps/d/ctl2"), -1);
    CHECK_EQ(sb_inbound_match(&cfg, "/pps/d/ctl/x"), -1);
    CHECK_EQ(sb_inbound_match(&cfg, "/pps/d"), -1);
    CHECK_EQ(sb_inbound_match(&cfg, "/pps/e/x"), 1);
    CHECK_EQ(sb_inbound_match(&cfg, "/pps/e/x/y/z"), 1);
    CHECK_EQ(sb_inbound_match(&cfg, "/pps/e"), -1);
    CHECK_EQ(sb_inbound_match(&cfg, "/pps/ee/x"), -1);
    CHECK_EQ(sb_inbound_match(&cfg, "/other/e/x"), -1);
    T_END();
}

static void test_password(void)
{
    char path[] = "/tmp/stele-brg-pw-XXXXXX";
    char pw[64], text[256];
    size_t n;
    int fd = mkstemp(path);

    T_BEGIN("T-BRG-013", "password file must be mode 0600 and owned by the bridge user; never echoed");
    CHECK(fd >= 0);
    if (fd >= 0) {
        CHECK_EQ(write(fd, "s3cr3t-pw\n", 10), 10);
        close(fd);
        snprintf(text, sizeof text, "[mqtt]\nusername = u\npassword_file = %s\n", path);
        CHECK_EQ(parse(text), 0);
        chmod(path, 0644);
        CHECK_EQ(sb_cfg_read_password(&cfg, pw, sizeof pw, &n, err, sizeof err), -1);
        CHECK(strstr(err, "0600") != NULL);
        CHECK(strstr(err, "s3cr3t") == NULL);
        chmod(path, 0640);
        CHECK_EQ(sb_cfg_read_password(&cfg, pw, sizeof pw, &n, err, sizeof err), -1);
        chmod(path, 0600);
        CHECK_EQ(sb_cfg_read_password(&cfg, pw, sizeof pw, &n, err, sizeof err), 0);
        CHECK_EQ(n, 9);
        CHECK_STR(pw, "s3cr3t-pw");
        chmod(path, 0400);
        CHECK_EQ(sb_cfg_read_password(&cfg, pw, sizeof pw, &n, err, sizeof err), -1);
        chmod(path, 0600);
        unlink(path);
        CHECK_EQ(sb_cfg_read_password(&cfg, pw, sizeof pw, &n, err, sizeof err), -1);
    }
    /* no password file configured: empty password, no error */
    CHECK_EQ(parse("[mqtt]\nusername = u\n"), 0);
    CHECK_EQ(sb_cfg_read_password(&cfg, pw, sizeof pw, &n, err, sizeof err), 0);
    CHECK_EQ(n, 0);
    T_END();
}

static void test_events(void)
{
    sb_events_spec_t e;

    T_BEGIN("T-BRG-014", "event stream specs (-e and events =) use the steled syntax");
    CHECK_EQ(sb_events_parse("udp:10.0.2.2:5599", &e, err, sizeof err), 0);
    CHECK(e.kind == SB_EVENTS_UDP && e.port == 5599 && !e.novalues);
    CHECK_STR(e.host, "10.0.2.2");
    CHECK_EQ(sb_events_parse("udp:10.0.2.2:5599,novalues", &e, err, sizeof err), 0);
    CHECK(e.novalues);
    CHECK_EQ(sb_events_parse("serial:/dev/ser1:115200", &e, err, sizeof err), 0);
    CHECK(e.kind == SB_EVENTS_SERIAL && e.port == 115200);
    CHECK_STR(e.host, "/dev/ser1");
    CHECK_EQ(sb_events_parse("", &e, err, sizeof err), 0);
    CHECK_EQ(e.kind, SB_EVENTS_OFF);
    CHECK_EQ(sb_events_parse("udp:host", &e, err, sizeof err), -1);
    CHECK_EQ(sb_events_parse("udp:host:0", &e, err, sizeof err), -1);
    CHECK_EQ(sb_events_parse("udp:h:1,novalue", &e, err, sizeof err), -1);
    CHECK_EQ(sb_events_parse("serial:/dev/x", &e, err, sizeof err), -1);
    CHECK_EQ(sb_events_parse("file:/x", &e, err, sizeof err), 0);
    CHECK_EQ(e.kind, SB_EVENTS_FILE);
    CHECK_STR(e.host, "/x");
    CHECK_EQ(sb_events_parse("-,novalues", &e, err, sizeof err), 0);
    CHECK(e.kind == SB_EVENTS_FILE && e.novalues && strcmp(e.host, "-") == 0);
    CHECK_EQ(sb_events_parse("file:", &e, err, sizeof err), -1);
    T_END();
}

int main(void)
{
    TAP_START("brg_config");
    test_valid();
    test_invalid();
    test_overlap();
    test_password();
    test_events();
    return tap_finish();
}
