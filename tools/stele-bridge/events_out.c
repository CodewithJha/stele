/* SPDX-License-Identifier: Apache-2.0 */
/* Turns the bridge's plain-data events into the JSON datagrams of
 * docs/INSPECTOR-UI.md section 3 with the serialiser of the core. */
#include <string.h>

#include "bridge.h"
#include "stele/events.h"

void sb_event_emit(void *ev, const sb_event_t *e)
{
    if (!ev)
        return;
    if (e->kind == SB_EV_BR) {
        stele_ev_br_t b;

        memset(&b, 0, sizeof b);
        b.link = e->link;
        b.state = e->state;
        b.broker = e->broker;
        b.client_id = e->client_id;
        b.root = e->root;
        b.published = e->published;
        b.acked = e->acked;
        b.inflight = e->inflight;
        b.inbound = e->inbound;
        b.rejected = e->rejected;
        b.reconnects = e->reconnects;
        b.purges = e->purges;
        b.type_conflicts = e->type_conflicts;
        b.stale = e->stale;
        b.last_error = e->last_error;
        b.backoff_ms = e->backoff_ms;
        stele_ev_br(ev, &b);
    } else if (e->kind == SB_EV_MAP) {
        stele_ev_map_t m;

        memset(&m, 0, sizeof m);
        m.path = e->path;
        m.attr = e->attr;
        m.topic = e->topic;
        m.retain = e->retain;
        m.qos = e->qos;
        m.qpp_type = e->qpp_type;
        stele_ev_map(ev, &m);
    }
}
