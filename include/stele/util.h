/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_UTIL_H
#define STELE_UTIL_H

#include <stddef.h>
#include <stdint.h>

/* Allocation wrappers. They record the largest single request so tests can
 * prove that a hostile length field never drives a large allocation. */
void *stele_alloc(size_t n);
void *stele_calloc(size_t n);
void *stele_realloc(void *p, size_t n);
void stele_free(void *p);
char *stele_strndup(const char *s, size_t n);
size_t stele_alloc_max(void);
void stele_alloc_max_reset(void);

/* Growable byte buffer. After an allocation failure err is set and further
 * appends are ignored. */
typedef struct stele_sbuf {
    char *p;
    size_t len;
    size_t cap;
    int err;
} stele_sbuf_t;

void stele_sbuf_init(stele_sbuf_t *sb);
void stele_sbuf_free(stele_sbuf_t *sb);
int stele_sbuf_append(stele_sbuf_t *sb, const void *data, size_t n);
int stele_sbuf_putc(stele_sbuf_t *sb, char c);

/* Bounded output: pos counts the bytes needed, bytes are copied only while
 * everything so far fits. A caller compares pos with cap afterwards. */
typedef struct stele_out {
    char *buf;
    size_t cap;
    size_t pos;
} stele_out_t;

void stele_out_put(stele_out_t *o, const void *data, size_t n);
void stele_out_putc(stele_out_t *o, char c);

/* Little-endian helpers. */
static inline void stele_put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static inline void stele_put_u32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++)
        p[i] = (uint8_t)(v >> (8 * i));
}

static inline void stele_put_u64(uint8_t *p, uint64_t v)
{
    for (int i = 0; i < 8; i++)
        p[i] = (uint8_t)(v >> (8 * i));
}

static inline uint16_t stele_get_u16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static inline uint32_t stele_get_u32(const uint8_t *p)
{
    uint32_t v = 0;
    for (int i = 3; i >= 0; i--)
        v = (v << 8) | p[i];
    return v;
}

static inline uint64_t stele_get_u64(const uint8_t *p)
{
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--)
        v = (v << 8) | p[i];
    return v;
}

#endif
