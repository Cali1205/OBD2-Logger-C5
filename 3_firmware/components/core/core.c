#include "core.h"
#include <ctype.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ================================================================ ISO-TP */
void isotp_rx_reset(isotp_rx_t *rx) { rx->len = rx->expected = 0; rx->next_sn = 0; rx->active = false; }

int isotp_rx_feed(isotp_rx_t *rx, const uint8_t *d, uint8_t n)
{
    if (n < 2) return ISOTP_MORE;
    uint8_t type = d[0] >> 4;
    if (type == 0) {                                   /* single frame */
        uint8_t l = d[0] & 0x0F;
        if (l == 0 || l > 7 || l > n - 1) return ISOTP_ERR;
        memcpy(rx->buf, d + 1, l); rx->len = rx->expected = l; rx->active = false;
        return ISOTP_DONE;
    }
    if (type == 1) {                                   /* first frame */
        uint16_t l = ((d[0] & 0x0F) << 8) | d[1];
        if (l < 8 || l > ISOTP_MAX) return ISOTP_ERR;
        rx->expected = l; rx->len = 0; rx->next_sn = 1; rx->active = true;
        for (uint8_t i = 2; i < n && rx->len < l; i++) rx->buf[rx->len++] = d[i];
        return ISOTP_SEND_FC;
    }
    if (type == 2) {                                   /* consecutive frame */
        if (!rx->active) return ISOTP_MORE;            /* stray frame of an older answer */
        if ((d[0] & 0x0F) != rx->next_sn) { rx->active = false; return ISOTP_ERR; }
        rx->next_sn = (rx->next_sn + 1) & 0x0F;
        for (uint8_t i = 1; i < n && rx->len < rx->expected; i++) rx->buf[rx->len++] = d[i];
        if (rx->len >= rx->expected) { rx->active = false; return ISOTP_DONE; }
        return ISOTP_MORE;
    }
    return ISOTP_MORE;                                 /* flow control from the other side: not for us */
}

void isotp_build_single(uint8_t out[8], const uint8_t *p, uint8_t n, uint8_t pad)
{
    memset(out, pad, 8);
    if (n > 7) n = 7;
    out[0] = n; memcpy(out + 1, p, n);
}

void isotp_build_fc(uint8_t out[8], uint8_t pad)
{
    memset(out, pad, 8);
    out[0] = 0x30; out[1] = 0x00; out[2] = 0x00;
}

/* ================================================================ UDS */
int uds_check(const uint8_t *r, size_t n, const uint8_t req[3], const uint8_t **payload, size_t *plen)
{
    if (n >= 3 && r[0] == 0x7F && r[1] == req[0]) return r[2] == 0x78 ? UDS_PENDING : UDS_NEGATIVE;
    if (n < 3 || r[0] != (uint8_t)(req[0] + 0x40) || r[1] != req[1] || r[2] != req[2]) return UDS_MISMATCH;
    *payload = r + 3; *plen = n - 3;
    return UDS_OK;
}

/* ================================================================ decoding
 * The order is jolt's (frontend/obd-decode.js):
 *     raw = bytes, most significant first;  two's complement if sign;  raw &= mask
 *     val = (raw + pre_offset) / divider * factor + offset;  |val| if amount;  bounds */
/* One "48°46'33.6\"N" inside s (ISO-8859-1, degree sign 0xB0) -> signed degrees and its hemisphere letter. */
static bool dms_part(const uint8_t *s, size_t n, double *val, char *hemi)
{
    for (size_t i = 0; i < n; i++) {
        if (!isdigit(s[i])) continue;
        size_t j = i;
        double deg = 0, min = 0;
        while (j < n && isdigit(s[j])) deg = deg * 10 + (s[j++] - '0');
        if (j >= n || s[j] != 0xB0) { i = j - 1; continue; }
        size_t k = ++j;
        while (j < n && isdigit(s[j])) min = min * 10 + (s[j++] - '0');
        if (j == k || j >= n || s[j] != 0x27) {          /* apostrophe after the minutes */ i = j - 1; continue; }
        char sec[16]; size_t m = 0;
        for (++j; j < n && (isdigit(s[j]) || s[j] == '.') && m < sizeof sec - 1; j++) sec[m++] = (char)s[j];
        sec[m] = 0;
        if (!m || j + 1 >= n || s[j] != '"' || !s[j + 1] || !strchr("NSEW", s[j + 1])) { i = j - 1; continue; }
        char *end; double se = strtod(sec, &end);
        if (*end || min >= 60 || se >= 60) return false;          /* jolt: an unusable part is skipped */
        *hemi = (char)s[j + 1];
        *val = (deg + min / 60 + se / 3600) * (*hemi == 'S' || *hemi == 'W' ? -1 : 1);
        return true;
    }
    return false;
}

/* jolt's gpsDms: NUL-separated parts, assigned by hemisphere letter; both needed, 0/0 is no fix. */
static bool gps_dms(const uint8_t *b, size_t n, double *lat, double *lon)
{
    bool has_lat = false, has_lon = false;
    for (size_t p = 0; p < n;) {
        size_t e = p;
        while (e < n && b[e]) e++;
        double v; char h;
        if (dms_part(b + p, e - p, &v, &h)) {
            if ((h == 'N' || h == 'S') && fabs(v) <= 90) { *lat = v; has_lat = true; }
            else if ((h == 'E' || h == 'W') && fabs(v) <= 180) { *lon = v; has_lon = true; }
        }
        p = e + 1;
    }
    return has_lat && has_lon && !(*lat == 0 && *lon == 0);
}

bool pf_decode(const pf_val_t *v, const uint8_t *b, size_t n, double *out)
{
    if (v->decode != PF_LINEAR) {
        double lat = 0, lon = 0;
        if (!b || !gps_dms(b, n, &lat, &lon)) return false;
        if (v->decode != PF_GPS_ALT) { *out = v->decode == PF_GPS_LAT ? lat : lon; return true; }
        /* bytes 28-29 after the two strings: height above the WGS84 ellipsoid + 501 m (evDash's ID.3
         * decoder), 0 = none; minus the geoid gives sea level like a GPS chip's (checked against an iPhone) */
        if (n < 30 || (b[28] | b[29]) == 0) return false;
        *out = (b[28] << 8 | b[29]) - 501 - geoid_height_m(lat, lon);
        return true;
    }
    if (!b || v->len == 0 || v->len > 7 || n < (size_t)v->first + v->len) return false;
    int64_t raw = 0;
    bool all_ff = true;
    for (uint8_t i = 0; i < v->len; i++) { raw = raw * 256 + b[v->first + i]; all_ff = all_ff && b[v->first + i] == 0xFF; }
    if (all_ff && !v->sign && !v->has_mask) return false;   /* the ECU's "no value": odometer 16777215, speed 255 */
    if (v->sign) {
        int64_t lim = (int64_t)1 << (v->len * 8 - 1);
        if (raw >= lim) raw -= lim * 2;
    }
    if (v->has_mask) raw = (int64_t)((int32_t)raw & (int32_t)v->mask);   /* JS: 32-bit AND */
    double val = ((double)raw + v->pre_offset) / v->divider * v->factor + v->offset;
    if (v->amount) val = fabs(val);
    if (v->has_min && val < v->min) return false;
    if (v->has_max && val > v->max) return false;
    if (isnan(val)) return false;
    *out = val;
    return true;
}

/* ================================================================ RAM buffer */
bool ring_put(ring_t *r, const char *line)
{
    size_t n = strlen(line) + 1;
    if (n > r->cap) return false;
    size_t cut = 0;
    while (r->len - cut + n > r->cap) cut = (size_t)((const char *)memchr(r->buf + cut, '\n', r->len - cut) - r->buf) + 1;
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
    return (w < 0 || (size_t)w >= cap - len) ? len : len + (size_t)w;
}

size_t lp_field_int(char *buf, size_t cap, size_t len, const char *name, int64_t v)
{
    int w = snprintf(buf + len, cap - len, "%s%s=%lldi", len ? "," : "", name, (long long)v);
    return (w < 0 || (size_t)w >= cap - len) ? len : len + (size_t)w;
}

void lp_escape_tag(char *out, size_t cap, const char *in)
{
    size_t o = 0;
    for (; *in && o + 2 < cap; in++) {
        if (*in == ',' || *in == ' ' || *in == '=') out[o++] = '\\';
        out[o++] = *in;
    }
    out[o] = 0;
}

/* ================================================================ configuration */
#define F_STR(k, m, req, sec) { k, CF_STR, offsetof(cfg_t, m), sizeof ((cfg_t *)0)->m, req, 0, sec }
#define F_NUM(k, t, m, lo, hi) { k, t, offsetof(cfg_t, m), sizeof ((cfg_t *)0)->m, lo, hi, false }
#define F_WIFI(i) F_STR("wifi" #i "_ssid", wifi_ssid[i - 1], 0, false), F_STR("wifi" #i "_pass", wifi_pass[i - 1], 0, true)
const cfg_field_t cfg_fields[] = {
    F_WIFI(1), F_WIFI(2), F_WIFI(3), F_WIFI(4),
    F_STR("influx_url", influx_url, 0, false),
    F_STR("influx_db", influx_db, 1, false),
    F_STR("influx_token", influx_token, 0, true),
    F_STR("vehicle", vehicle, 1, false),
    F_NUM("interval_s", CF_INT, interval_s, 1, 3600),
    F_NUM("v_awake", CF_REAL, v_awake, 6, 16),
    F_NUM("quiet_after_s", CF_INT, quiet_after_s, 30, 86400),
    F_NUM("quiet_len_s", CF_INT, quiet_len_s, 30, 3600),
    F_NUM("sleep_check_s", CF_INT, sleep_check_s, 5, 3600),
    F_NUM("upload_every_s", CF_INT, upload_every_s, 10, 86400),
    F_NUM("pending_retry_s", CF_INT, pending_retry_s, 60, 86400),
    F_NUM("trip_gap_s", CF_INT, trip_gap_s, 30, 7200),
    F_NUM("keep_files", CF_INT, keep_files, 0, 1),
    F_NUM("can_pad", CF_INT, can_pad, 0, 255),
    F_NUM("ble", CF_INT, ble, 0, 1),
    { "ble_pin", CF_INT, offsetof(cfg_t, ble_pin), sizeof(int), 0, 999999, true },
    F_STR("ble_name", ble_name, 1, false),
    F_STR("jolt_url", jolt_url, 0, false),
    F_STR("jolt_token", jolt_token, 0, true),
    F_NUM("jolt_every_s", CF_INT, jolt_every_s, 5, 600),
    F_NUM("car2x", CF_INT, car2x, 0, 1),
    F_NUM("upload_fill_pct", CF_INT, upload_fill_pct, 0, 100),
    F_NUM("upload_force_pct", CF_INT, upload_force_pct, 0, 100),
};
const size_t cfg_nfields = sizeof cfg_fields / sizeof cfg_fields[0];

void cfg_defaults(cfg_t *c)
{
    memset(c, 0, sizeof *c);
    strcpy(c->vehicle, "idbuzz");
    strcpy(c->influx_db, "car");
    c->interval_s = 5; c->v_awake = 13.0; c->quiet_after_s = 300; c->quiet_len_s = 180;
    c->sleep_check_s = 20; c->upload_every_s = 60; c->pending_retry_s = 900; c->trip_gap_s = 300;
    c->keep_files = 0; c->can_pad = 0x55;
    c->ble = 1; c->ble_pin = 123456; strcpy(c->ble_name, "OBD2-Logger");
    c->jolt_every_s = 15; c->car2x = 0; c->upload_fill_pct = 80; c->upload_force_pct = 90;
}

const cfg_field_t *cfg_find(const char *key)
{
    for (size_t i = 0; i < cfg_nfields; i++) if (!strcmp(cfg_fields[i].key, key)) return &cfg_fields[i];
    return NULL;
}

int cfg_set(cfg_t *c, const char *key, const char *val)
{
    const cfg_field_t *f = cfg_find(key);
    if (!f) return CFG_UNKNOWN;
    char *dst = (char *)c + f->off;
    if (f->type == CF_STR) {
        size_t l = strlen(val);
        if (strstr(key, "_url")) while (l && val[l - 1] == '/') l--;
        if (l >= f->size || (f->min > 0 && l == 0)) return CFG_BAD_VALUE;
        for (size_t i = 0; i < l; i++) if ((unsigned char)val[i] < 0x20) return CFG_BAD_VALUE;
        if (!strcmp(key, "jolt_token") && strpbrk(val, "\"\\")) return CFG_BAD_VALUE;   /* goes into JSON as is */
        memcpy(dst, val, l); dst[l] = 0;
        return CFG_OK;
    }
    char *end;
    double v = f->type == CF_INT ? (double)strtol(val, &end, 0) : strtod(val, &end);
    if (end == val || *end || !(v >= f->min && v <= f->max)) return CFG_BAD_VALUE;
    if (f->type == CF_INT) *(int *)dst = (int)v; else *(double *)dst = v;
    return CFG_OK;
}

bool cfg_line(cfg_t *c, const char *line)
{
    char key[32], val[200];
    while (*line == ' ' || *line == '\t') line++;
    if (*line == '#' || *line == ';' || *line == 0 || *line == '\r' || *line == '\n') return true;
    const char *eq = strchr(line, '=');
    if (!eq || (size_t)(eq - line) >= sizeof key) return false;
    size_t kl = (size_t)(eq - line);
    memcpy(key, line, kl); key[kl] = 0;
    while (kl && (key[kl - 1] == ' ' || key[kl - 1] == '\t')) key[--kl] = 0;
    eq++;
    while (*eq == ' ' || *eq == '\t') eq++;
    snprintf(val, sizeof val, "%s", eq);
    size_t vl = strlen(val);
    while (vl && (val[vl - 1] == '\r' || val[vl - 1] == '\n' || val[vl - 1] == ' ' || val[vl - 1] == '\t')) val[--vl] = 0;
    return cfg_set(c, key, val) == CFG_OK;
}

size_t cfg_get(const cfg_t *c, const cfg_field_t *f, char *out, size_t cap, bool redact)
{
    const char *src = (const char *)c + f->off;
    int w;
    if (redact && f->secret) w = snprintf(out, cap, "%s", f->type != CF_STR || src[0] ? "***" : "");
    else if (f->type == CF_STR) w = snprintf(out, cap, "%s", src);
    else if (f->type == CF_INT && !strcmp(f->key, "can_pad")) w = snprintf(out, cap, "0x%02X", *(const int *)src);
    else if (f->type == CF_INT) w = snprintf(out, cap, "%d", *(const int *)src);
    else w = snprintf(out, cap, "%.10g", *(const double *)src);
    return w < 0 || (size_t)w >= cap ? 0 : (size_t)w;
}

/* the field named by a "key=value" line, NULL for comments and anything else */
static const cfg_field_t *line_key(const char *s, size_t n)
{
    while (n && (*s == ' ' || *s == '\t')) { s++; n--; }
    const char *eq = memchr(s, '=', n);
    if (!eq) return NULL;
    size_t kl = (size_t)(eq - s);
    while (kl && (s[kl - 1] == ' ' || s[kl - 1] == '\t')) kl--;
    char key[32];
    if (kl == 0 || kl >= sizeof key) return NULL;
    memcpy(key, s, kl); key[kl] = 0;
    return cfg_find(key);
}

size_t cfg_rewrite(const cfg_t *c, const char *old, char *out, size_t cap)
{
    bool done[64] = { 0 };
    if (cfg_nfields > sizeof done) return 0;
    cfg_t def; cfg_defaults(&def);
    size_t o = 0;
    char v[200], d[200];
#define PUT(...) do { int w_ = snprintf(out + o, cap - o, __VA_ARGS__); if (w_ < 0 || (size_t)w_ >= cap - o) return 0; o += (size_t)w_; } while (0)
    while (old && *old) {
        const char *nl = strchr(old, '\n');
        size_t n = nl ? (size_t)(nl - old) : strlen(old);
        size_t body = n && old[n - 1] == '\r' ? n - 1 : n;
        const cfg_field_t *f = line_key(old, body);
        if (!f) PUT("%.*s\n", (int)body, old);
        else if (!done[f - cfg_fields]) {      /* a key written twice keeps only its first place */
            done[f - cfg_fields] = true;
            cfg_get(c, f, v, sizeof v, false);
            PUT("%s=%s\n", f->key, v);
        }
        old += nl ? n + 1 : n;
    }
    for (size_t i = 0; i < cfg_nfields; i++) {
        if (done[i]) continue;
        cfg_get(c, &cfg_fields[i], v, sizeof v, false);
        cfg_get(&def, &cfg_fields[i], d, sizeof d, false);
        if (strcmp(v, d)) PUT("%s=%s\n", cfg_fields[i].key, v);
    }
#undef PUT
    return o;
}

/* ================================================================ trips and charges */
#define CHARGE_A 1.0          /* current into the battery at standstill that counts as charging */
#define CHARGE_END_MS 120000  /* no charging current for this long ends a charge */

void sess_init(sess_t *s, int trip_gap_s) { memset(s, 0, sizeof *s); s->trip_gap_ms = trip_gap_s * 1000; }

static void acc_start(sess_acc_t *a, const sample_t *x)
{
    memset(a, 0, sizeof *a);
    a->active = true; a->start_ms = a->last_ms = a->last_active_ms = x->dev_ms;
}

static void acc_add(sess_acc_t *a, const sample_t *x, bool is_active)
{
    a->last_ms = x->dev_ms;
    if (is_active) a->last_active_ms = x->dev_ms;
    if (x->has_soc) { if (!a->has_soc) a->soc0 = x->soc; a->soc1 = x->soc; a->has_soc = true; }
    if (x->has_odo) { if (!a->has_odo) a->odo0 = x->odo; a->odo1 = x->odo; a->has_odo = true; }
    if (x->has_dis) { if (!a->has_dis) a->dis0 = x->dis_kwh; a->dis1 = x->dis_kwh; a->has_dis = true; }
    if (x->has_chg) { if (!a->has_chg) a->chg0 = x->chg_kwh; a->chg1 = x->chg_kwh; a->has_chg = true; }
    if (x->has_gps) { if (!a->has_gps) { a->lat0 = x->lat; a->lon0 = x->lon; } a->lat1 = x->lat; a->lon1 = x->lon; a->has_gps = true; }
    if (x->has_speed && x->speed > a->vmax) a->vmax = x->speed;
    if (x->has_current && x->has_voltage) {
        double p = x->current_a * x->voltage_v / 1000.0;
        if (p > a->pmax_kw) a->pmax_kw = p;
        if (is_active) { a->psum_kw += p; a->pn++; }
    }
    if (x->has_temp) { a->tsum += x->outside_c; a->tn++; }
}

static size_t acc_line(const sess_acc_t *a, char kind, char *out, size_t cap)
{
    char f[520]; size_t n = 0;
    int64_t end = a->last_active_ms;
    n = lp_field_int(f, sizeof f, n, "duration_s", (end - a->start_ms) / 1000);
    if (a->has_soc) { n = lp_field(f, sizeof f, n, "soc_start", a->soc0); n = lp_field(f, sizeof f, n, "soc_end", a->soc1); }
    if (a->has_odo) { n = lp_field(f, sizeof f, n, "odo_start", a->odo0); n = lp_field(f, sizeof f, n, "odo_end", a->odo1); }
    if (kind == 'T') {
        double km = a->has_odo ? a->odo1 - a->odo0 : 0;
        if (a->has_odo) n = lp_field(f, sizeof f, n, "distance_km", km);
        if (a->has_dis && a->has_chg) {
            double used = (a->dis1 - a->dis0) - (a->chg1 - a->chg0);
            n = lp_field(f, sizeof f, n, "energy_kwh", used);
            n = lp_field(f, sizeof f, n, "recup_kwh", a->chg1 - a->chg0);
            if (km >= 1) n = lp_field(f, sizeof f, n, "kwh_per_100km", used / km * 100.0);
        }
        n = lp_field(f, sizeof f, n, "speed_max_kmh", a->vmax);
        if (a->has_gps) {
            n = lp_field_prec(f, sizeof f, n, "lat_start", a->lat0, 6); n = lp_field_prec(f, sizeof f, n, "lon_start", a->lon0, 6);
            n = lp_field_prec(f, sizeof f, n, "lat_end", a->lat1, 6); n = lp_field_prec(f, sizeof f, n, "lon_end", a->lon1, 6);
        }
    } else {
        if (a->has_chg) n = lp_field(f, sizeof f, n, "energy_kwh", (a->chg1 - a->chg0) - (a->has_dis ? a->dis1 - a->dis0 : 0));
        n = lp_field(f, sizeof f, n, "power_max_kw", a->pmax_kw);
        if (a->pn) n = lp_field(f, sizeof f, n, "power_avg_kw", a->psum_kw / a->pn);
        /* AC on-board chargers of the MEB end at 11 kW; anything clearly above came through the DC pins */
        n = lp_field_int(f, sizeof f, n, "dc", a->pmax_kw > 12.5 ? 1 : 0);
        if (a->has_gps) { n = lp_field_prec(f, sizeof f, n, "lat", a->lat0, 6); n = lp_field_prec(f, sizeof f, n, "lon", a->lon0, 6); }
    }
    if (a->tn) n = lp_field(f, sizeof f, n, "outside_temp_c", a->tsum / a->tn);
    int w = snprintf(out, cap, "%c %lld %s", kind, (long long)a->start_ms, f);
    return (w < 0 || (size_t)w >= cap) ? 0 : (size_t)w;
}

/* a trip without a kilometre and under a minute, or a charge without energy, is noise */
static bool trip_worth(const sess_acc_t *a) { return (a->last_active_ms - a->start_ms) >= 60000 || (a->has_odo && a->odo1 > a->odo0); }
static bool charge_worth(const sess_acc_t *a) { return (a->last_active_ms - a->start_ms) >= 120000; }

size_t sess_feed(sess_t *s, const sample_t *x, char *out, size_t cap)
{
    bool moving = x->has_speed && x->speed >= 1.0;
    bool charging_now = x->has_current && x->current_a > CHARGE_A && (!x->has_speed || x->speed < 1.0);

    /* --- a running charge ends when the car moves or the current stays away */
    if (s->charge.active) {
        if (moving || (!charging_now && x->dev_ms - s->charge.last_active_ms > CHARGE_END_MS)) {
            sess_acc_t done = s->charge; s->charge.active = false; s->charge_streak = 0;
            if (charge_worth(&done)) return acc_line(&done, 'C', out, cap);
        }
    }
    /* --- a running trip ends with a long standstill or when charging begins */
    if (s->trip.active) {
        bool charge_begins = charging_now && s->charge_streak >= 1;
        if (charge_begins || (!moving && x->dev_ms - s->trip.last_active_ms > s->trip_gap_ms)) {
            sess_acc_t done = s->trip; s->trip.active = false;
            if (trip_worth(&done)) return acc_line(&done, 'T', out, cap);
        }
    }
    /* --- starts and bookkeeping (reached once per sample, after all endings are reported) */
    if (charging_now) s->charge_streak++; else if (!s->charge.active) s->charge_streak = 0;
    if (!s->charge.active && charging_now && s->charge_streak >= 2 && !s->trip.active) acc_start(&s->charge, x);
    if (!s->trip.active && moving && !s->charge.active) acc_start(&s->trip, x);
    if (s->charge.active) acc_add(&s->charge, x, charging_now);
    if (s->trip.active) acc_add(&s->trip, x, moving);
    return 0;
}

size_t sess_flush(sess_t *s, char *out, size_t cap)
{
    if (s->charge.active) {
        sess_acc_t d = s->charge; s->charge.active = false; s->charge_streak = 0;
        if (charge_worth(&d)) return acc_line(&d, 'C', out, cap);
    }
    if (s->trip.active) {
        sess_acc_t d = s->trip; s->trip.active = false;
        if (trip_worth(&d)) return acc_line(&d, 'T', out, cap);
    }
    return 0;
}

size_t sess_peek(const sess_t *s, char *out, size_t cap)
{
    if (s->charge.active && charge_worth(&s->charge)) return acc_line(&s->charge, 'C', out, cap);
    if (s->trip.active && trip_worth(&s->trip)) return acc_line(&s->trip, 'T', out, cap);
    return 0;
}

bool sess_busy(const sess_t *s, int64_t now)
{
    if (s->charge.active && now - s->charge.last_active_ms <= CHARGE_END_MS) return true;
    if (s->trip.active && now - s->trip.last_active_ms <= 30000) return true;
    return false;
}

/* ================================================================ stored line -> line protocol */
size_t line_to_lp(const char *line, const char *vtag, const sync_pt_t *pts, size_t npts, char *out, size_t cap)
{
    const char *table = line[0] == 'S' ? "signals" : line[0] == 'T' ? "trips" : line[0] == 'C' ? "charges" : line[0] == 'V' ? "cam" : line[0] == 'U' ? "uploads" : NULL;
    if (!table || line[1] != ' ') return 0;
    char *end;
    long long dev = strtoll(line + 2, &end, 10);
    if (end == line + 2 || *end != ' ' || end[1] == 0 || end[1] == '\n' || end[1] == '\r') return 0;
    const char *fields = end + 1;
    size_t fl = strcspn(fields, "\r\n");
    int64_t utc;
    if (!timefix_map(pts, npts, dev, &utc)) return 0;
    int w = snprintf(out, cap, "%s,vehicle=%s %.*s %lld\n", table, vtag, (int)fl, fields, (long long)utc);
    return (w < 0 || (size_t)w >= cap) ? 0 : (size_t)w;
}
