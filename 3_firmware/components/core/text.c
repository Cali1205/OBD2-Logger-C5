/* Small text helpers: the RAM ring, dates and clock references, line protocol. */
#include "core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ================================================================ RAM buffer */
bool ring_put(ring_t *r, const char *line)
{
    size_t n = strlen(line) + 1;
    if (n > r->cap) return false;
    size_t cut = 0;
    for (; r->len - cut + n > r->cap; r->dropped++) cut = (size_t)((const char *)memchr(r->buf + cut, '\n', r->len - cut) - r->buf) + 1;
    ring_drop(r, r->gone + cut);
    memcpy(r->buf + r->len, line, n - 1);
    r->buf[r->len + n - 1] = '\n';
    r->len += n;
    return true;
}

void ring_drop(ring_t *r, uint64_t upto)
{
    if (upto <= r->gone) return;
    size_t k = upto - r->gone > r->len ? r->len : (size_t)(upto - r->gone);
    memmove(r->buf, r->buf + k, r->len - k);
    r->len -= k; r->gone += k;
}

/* ================================================================ time */
bool timefix_map(const sync_pt_t *p, size_t n, int64_t dev, int64_t *utc)
{
    if (n == 0) return false;
    if (n == 1 || dev <= p[0].dev_ms) { *utc = dev + (p[0].utc_ms - p[0].dev_ms); return true; }
    if (dev >= p[n - 1].dev_ms) { *utc = dev + (p[n - 1].utc_ms - p[n - 1].dev_ms); return true; }
    for (size_t i = 1; i < n; i++) {
        if (dev <= p[i].dev_ms) {
            int64_t dd = p[i].dev_ms - p[i - 1].dev_ms, du = p[i].utc_ms - p[i - 1].utc_ms;
            *utc = dd > 0 ? p[i - 1].utc_ms + (int64_t)((double)(dev - p[i - 1].dev_ms) * (double)du / (double)dd)
                          : p[i].utc_ms;
            return true;
        }
    }
    return false;
}

/* seconds since 1970-01-01 (days-from-civil, Howard Hinnant) */
static int64_t utc_from_civil(int y, int mo, int d, int h, int mi, int se)
{
    int yy = y - (mo <= 2);
    int64_t era = (yy >= 0 ? yy : yy - 399) / 400;
    int yoe = yy - (int)era * 400;
    int doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (era * 146097 + doe - 719468) * 86400 + h * 3600 + mi * 60 + se;
}

int64_t http_date_parse(const char *s)
{
    static const char mon[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    int d, y, h, mi, se; char m[4] = {0};
    const char *c = strchr(s, ',');
    if (!c) return -1;
    if (sscanf(c + 1, " %d %3s %d %d:%d:%d", &d, m, &y, &h, &mi, &se) != 6) return -1;
    const char *f = strstr(mon, m);
    if (!f || y < 2024 || d < 1 || d > 31) return -1;
    return utc_from_civil(y, (int)(f - mon) / 3 + 1, d, h, mi, se);
}

int64_t meb_car_utc_ms(const uint8_t *pl, size_t pn)
{
    if (pn < 7) return -1;
    int y = 2000 + pl[1], mo = pl[2], d = pl[3], h = pl[4], mi = pl[5], se = pl[6];
    /* a freshly woken OCU that has no time yet counts up from 2226-01-01 (year byte E2, seen 2026-12-09) */
    if (y < 2024 || y > 2099 || mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || se > 59) return -1;
    return utc_from_civil(y, mo, d, h, mi, se) * 1000 + 500;   /* whole seconds: the middle of one */
}

/* ================================================================ text */
size_t lp_field(char *buf, size_t cap, size_t len, const char *name, double v)
{
    return lp_field_prec(buf, cap, len, name, v, 3);
}

size_t lp_field_prec(char *buf, size_t cap, size_t len, const char *name, double v, int decimals)
{
    char num[40];
    snprintf(num, sizeof num, "%.*f", decimals, v);
    char *dot = strchr(num, '.');
    if (dot) {
        char *e = num + strlen(num) - 1;
        while (e > dot && *e == '0') *e-- = 0;
        if (e == dot) *e = 0;
    }
    if (!strcmp(num, "-0")) strcpy(num, "0");
    int w = snprintf(buf + len, cap - len, "%s%s=%s", len ? "," : "", name, num);
    if (w >= 0 && (size_t)w < cap - len) return len + (size_t)w;
    if (len < cap) buf[len] = 0;                  /* no half field left behind */
    return len;
}

size_t lp_field_int(char *buf, size_t cap, size_t len, const char *name, int64_t v)
{
    int w = snprintf(buf + len, cap - len, "%s%s=%lldi", len ? "," : "", name, (long long)v);
    if (w >= 0 && (size_t)w < cap - len) return len + (size_t)w;
    if (len < cap) buf[len] = 0;
    return len;
}

void lp_escape_tag(char *out, size_t cap, const char *in)
{
    size_t o = 0;
    for (; *in && o + 2 < cap; in++) {
        if (*in == ',' || *in == ' ' || *in == '=') out[o++] = '\\';
        out[o++] = *in;
    }
    /* at the end it would escape the space before the fields */
    for (size_t i = o; i && out[i - 1] == '\\'; i--) out[i - 1] = '_';
    out[o] = 0;
}

void url_encode(char *out, size_t cap, const char *in)
{
    size_t o = 0;
    for (; *in && o + 3 < cap; in++) {
        unsigned char c = (unsigned char)*in;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr("-._~", c)) out[o++] = (char)c;
        else o += (size_t)snprintf(out + o, cap - o, "%%%02X", c);
    }
    out[o] = 0;
}

static const char PARTIAL[] = "partial write";

size_t influx_scan(size_t seen, const char *data, size_t n)
{
    for (size_t i = 0; i < n && PARTIAL[seen]; i++) seen = data[i] == PARTIAL[seen] ? seen + 1 : data[i] == PARTIAL[0];
    return seen;
}

bool influx_written(int status, size_t seen, const char *start)
{
    /* InfluxDB writes the good lines of a batch and names the rest (400 "partial write ..."): repeating it
     * changes nothing. Any other 400 (database name, a proxy) wrote nothing, so the data stays. "parsing failed" is a batch
     * without one good line: it would fail for ever and hold up everything behind it. */
    return (status >= 200 && status < 300) ||
           (status == 400 && (seen == sizeof PARTIAL - 1 || strstr(start, "parsing failed")));
}

/* ================================================================ upload through the phone */
bool up_next(const char *body, size_t len, size_t *pos, const char **line, size_t *n)
{
    if (*pos >= len) return false;
    *line = body + *pos;
    const char *end = memchr(*line, '\n', len - *pos);
    *n = end ? (size_t)(end - *line) : len - *pos;
    *pos += *n + 1;
    return true;
}

size_t up_bytes(const char *body, size_t len) { return len + (len && body[len - 1] != '\n'); }

bool up_reply(const char *arg, uint32_t id, int *status, char *text, size_t cap)
{
    char *e;
    if (strtoul(arg, &e, 10) != id || e == arg || *e != ' ') return false;
    const char *s = e + 1;
    long st = strtol(s, &e, 10);
    if (e == s || (*e && *e != ' ')) return false;
    *status = (int)st;
    snprintf(text, cap, "%s", *e ? e + 1 : "");
    return true;
}
