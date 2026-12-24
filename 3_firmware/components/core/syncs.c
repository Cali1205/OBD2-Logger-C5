/* Sync points: where the device clock met real time. One list per epoch for timefix_map, built from
 * SYNC.CSV (card) or from the list kept in NVS (card-less). */
#include "core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A point behind the newest one is either a late writer (same offset to real time) or the epoch number
 * used before (another offset): then what is there belongs to that earlier life. */
static bool same_clock(int64_t dev1, int64_t utc1, int64_t dev2, int64_t utc2)
{
    return llabs((utc2 - dev2) - (utc1 - dev1)) < 60000;
}

size_t sync_pt_add(sync_pt_t *p, size_t n, size_t max, int64_t dev, int64_t utc)
{
    if (n && dev <= p[n - 1].dev_ms) {                        /* keeps the list strictly ascending */
        if (same_clock(p[n - 1].dev_ms, p[n - 1].utc_ms, dev, utc)) return n;
        n = 0;
    }
    if (n == max) { memmove(p + 1, p + 2, (max - 2) * sizeof *p); n--; }   /* the first and the newest stay */
    p[n].dev_ms = dev; p[n].utc_ms = utc;
    return n + 1;
}

size_t sync_pt_line(sync_pt_t *p, size_t n, size_t max, uint32_t epoch, const char *line)
{
    unsigned e; long long d, u;
    if (sscanf(line, "%x,%lld,%lld", &e, &d, &u) != 3 || e != epoch) return n;
    return sync_pt_add(p, n, max, d, u);
}

/* the entry that goes when the list is full: an epoch with nothing left to date, else the second point of
 * the epoch with the most (its first and newest stay), else the oldest */
static size_t sync_victim(const nsync_t *s, size_t n, uint16_t epoch, sync_waiting_fn waiting, void *ctx)
{
    for (size_t i = 0; i < n; i++) if (s[i].epoch != epoch && !waiting(ctx, s[i].epoch)) return i;
    size_t first = 0, most = 0;
    for (size_t i = 0; i < n; i++) {
        size_t c = 0;
        for (size_t j = 0; j < n; j++) c += s[j].epoch == s[i].epoch;
        if (c > most) { most = c; first = i; }
    }
    for (size_t j = first + 1; most > 1 && j < n; j++) if (s[j].epoch == s[first].epoch) return j;
    return 0;
}

bool sync_list_add(nsync_t *s, size_t *count, size_t max, uint16_t epoch, int64_t dev, int64_t utc,
                   sync_waiting_fn waiting, void *ctx)
{
    size_t n = *count, last = n;
    while (last && s[last - 1].epoch != epoch) last--;
    if (last && dev <= s[last - 1].dev) {
        if (same_clock(s[last - 1].dev, s[last - 1].utc, dev, utc)) return false;
        size_t k = 0;
        for (size_t i = 0; i < n; i++) if (s[i].epoch != epoch) s[k++] = s[i];
        n = k;
    }
    if (n == max) {
        size_t drop = sync_victim(s, n, epoch, waiting, ctx);
        memmove(s + drop, s + drop + 1, (n - drop - 1) * sizeof *s);
        n--;
    }
    s[n] = (nsync_t){ epoch, dev, utc };
    *count = n + 1;
    return true;
}

size_t sync_list_points(const nsync_t *s, size_t n, uint16_t epoch, sync_pt_t *p, size_t max)
{
    size_t np = 0;
    for (size_t i = 0; i < n; i++) if (s[i].epoch == epoch) np = sync_pt_add(p, np, max, s[i].dev, s[i].utc);
    return np;
}
