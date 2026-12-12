/* SPDX-License-Identifier: Apache-2.0 */
/* T-SCAN-HOST-001: minimal host-core rewrite of Qt's navigator client.
 * Source: qtbase v5.6.3 src/plugins/platforms/qnx/qqnxnavigatorpps.cpp:63-174,
 * commit e6f8b072d2bf15f8b82bede48ff29ce8ac8dbd9a (2017-09-06).
 * Preserves the O_RDWR control-object pattern, request/reply wire format and
 * two-colon response parser. POSIX/Qt calls become the in-process Stele API.
 */
#include <stdio.h>
#include <string.h>

#include "../support/helpers.h"
#include "../tap.h"
#include "stele/delta.h"
#include "stele/tree.h"

int main(void)
{
    T_BEGIN("T-SCAN-HOST-001", "historical Qt navigator request/reply on the host core");
    stele_tree_t *tree = stele_tree_new(NULL);
    stele_node_t *control = NULL;
    CHECK(tree != NULL);
    CHECK_EQ(stele_tree_mkdir(tree, "services", 0777, 0, 0, NULL, NULL), 0);
    CHECK_EQ(stele_tree_mkdir(tree, "services/navigator", 0777, 0, 0, NULL, NULL), 0);
    CHECK_EQ(stele_tree_create(tree, "services/navigator/control", 0666,
                               0, 0, 0, NULL, &control), 0);
    CHECK_EQ(th_write(tree, control, "res::ready\nid::0\n"), 0);

    /* qqnxnavigatorpps.cpp:63-79: open the navigator control object O_RDWR. */
    stele_open_opts_t opts;
    stele_ocb_t *client = NULL;
    CHECK_EQ(stele_parse_opts("", &opts), 0);
    CHECK_EQ(stele_ocb_open(tree, control, &opts, &client), 0);
    stele_open_opts_free(&opts);
    stele_ocb_set_access(client, 1, 1, NULL);

    char buf[4096];
    size_t n = 0;
    CHECK_EQ(stele_ocb_read(client, buf, sizeof(buf) - 1, &n), 0);
    CHECK(n > 0);

    /* Lines 89-104: write msg::invoke and dat::<url> to the control object. */
    CHECK_EQ(th_write_as(tree, control,
                         "msg::invoke\ndat::https%3A%2F%2Fexample.invalid%2F\n",
                         client, NULL), 0);
    CHECK_STR(th_attr(control, "msg"), "invoke");
    CHECK_STR(th_attr(control, "dat"), "https%3A%2F%2Fexample.invalid%2F");
    CHECK(!stele_ocb_readable(client));

    /* Lines 106-125: read the navigator response after a server-side write. */
    CHECK_EQ(th_write(tree, control, "res::invoke\nid::42\n"), 0);
    CHECK(stele_ocb_readable(client));
    CHECK_EQ(stele_ocb_read(client, buf, sizeof(buf) - 1, &n), 0);
    buf[n] = '\0';

    /* Lines 137-174: validate @control and split attributes at two colons. */
    const char *res = NULL;
    const char *id = NULL;
    int line_number = 0;
    for (char *line = strtok(buf, "\n"); line; line = strtok(NULL, "\n")) {
        if (line_number++ == 0) {
            CHECK_STR(line, "@control");
            continue;
        }
        char *first = strchr(line, ':');
        char *second = first ? strchr(first + 1, ':') : NULL;
        if (!first || !second)
            continue;
        *first = '\0';
        *second = '\0';
        if (strcmp(line, "res") == 0)
            res = second + 1;
        else if (strcmp(line, "id") == 0)
            id = second + 1;
    }
    CHECK(res && strcmp(res, "invoke") == 0);
    CHECK(id && strcmp(id, "42") == 0);

    stele_ocb_close(client);
    stele_tree_free(tree);
    T_END();
}
