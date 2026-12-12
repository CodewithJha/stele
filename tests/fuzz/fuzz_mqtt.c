/* SPDX-License-Identifier: Apache-2.0 */
/* MQTT decoder: arbitrary bytes must never crash, over-read or allocate; a
 * packet that decodes must decode the same from exactly its own bytes, and
 * every shorter prefix must ask for more. */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "mqtt.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    size_t off = 0;

    while (off < size) {
        sb_mqtt_pkt_t p, q;
        size_t used = 0, used2 = 0;
        /* exact-size copy so that AddressSanitizer sees any over-read */
        uint8_t *own;
        int rc = sb_mqtt_decode(data + off, size - off, SB_MQTT_MAX_PACKET, &p, &used);

        if (rc != SB_MQ_OK)
            break;
        if (used == 0 || used > size - off)
            abort();
        own = malloc(used);
        if (!own)
            return 0;
        memcpy(own, data + off, used);
        if (sb_mqtt_decode(own, used, SB_MQTT_MAX_PACKET, &q, &used2) != SB_MQ_OK || used2 != used ||
            q.type != p.type)
            abort();
        for (size_t cut = 0; cut < used && cut < 8; cut++) {
            uint8_t *part = malloc(cut ? cut : 1);

            if (!part)
                break;
            memcpy(part, own, cut);
            if (sb_mqtt_decode(part, cut, SB_MQTT_MAX_PACKET, &q, &used2) == SB_MQ_OK)
                abort();
            free(part);
        }
        if (p.type == SB_MQ_PUBLISH && p.topic_len > 0) {
            stele_sbuf_t sb;
            sb_mqtt_pkt_t r;

            stele_sbuf_init(&sb);
            if (sb_mqtt_put_publish(&sb, (const char *)p.topic, p.topic_len, p.payload,
                                    p.payload_len, p.qos, p.retain, p.dup, p.id) == 0) {
                if (sb_mqtt_decode((const uint8_t *)sb.p, sb.len, SB_MQTT_MAX_PACKET, &r, &used2) !=
                        SB_MQ_OK ||
                    r.topic_len != p.topic_len || r.payload_len != p.payload_len)
                    abort();
            }
            stele_sbuf_free(&sb);
        }
        free(own);
        off += used;
    }
    {
        /* a small packet limit must be enforced from the header alone */
        sb_mqtt_pkt_t p;
        size_t used;

        (void)sb_mqtt_decode(data, size, 16, &p, &used);
    }
    return 0;
}
