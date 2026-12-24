/* Platform profile: which control units exist, what is asked, how answers become numbers.
 * Generated from jolt's frontend/platforms/<id>.js by tools/gen_profile.js - same fields, same order
 * of operations (see decode.c). */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    const char *name;
    uint32_t tx_id;      /* request identifier */
    uint32_t rx_id;      /* response identifier */
    bool ext;            /* 29-bit identifiers */
} pf_addr_t;

typedef struct {
    const char *name;
    uint8_t first;       /* jolt: downhill - first payload byte after the acknowledgement */
    uint8_t len;         /* jolt: len_total - bytes, most significant first */
    bool sign, amount, has_mask, has_min, has_max;
    uint32_t mask;
    double pre_offset, divider, factor, offset, min, max;
    uint8_t decode;      /* jolt: decode - PF_LINEAR (the fields above) or a named decoder */
    uint8_t put;         /* jolt: put - decimals worth keeping */
} pf_val_t;
enum { PF_LINEAR = 0, PF_GPS_LAT, PF_GPS_LON, PF_GPS_ALT };

typedef struct {
    uint8_t req[3];      /* service + data identifier, e.g. 22 02 8C */
    uint8_t addr;        /* index into addrs */
    uint16_t rarely;     /* 0 = every round, n = every n-th round */
    bool required;
    uint8_t nvals;
    const pf_val_t *vals; /* first entry is the row itself, the rest its `also` */
} pf_query_t;

typedef struct {
    const char *id;
    const pf_addr_t *addrs;
    size_t naddrs;
    const pf_query_t *queries;
    size_t nqueries;
} pf_profile_t;

extern const pf_profile_t profile_meb;
#define PF_ADDRS 8           /* at most, for tables with an entry per unit or query: the generated file checks it */
#define PF_QUERIES 128

/* MEB: gross charge level of the battery and the one the dashboard shows. */
static inline double meb_soc_bms(double raw) { return raw / 2.5; }
static inline double meb_soc_hmi(double bms)
{
    double v = bms * 51.0 / 46.0 - 6.4;
    return v < 0 ? 0 : (v > 100 ? 100 : v);
}
