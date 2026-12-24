#include "core.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
    char *end;                               /* never base 0: a PIN with a leading zero would be read as octal */
    double v = f->type == CF_INT ? (double)strtol(val, &end, strpbrk(val, "xX") ? 16 : 10) : strtod(val, &end);
    if (end == val || *end || !(v >= f->min && v <= f->max)) return CFG_BAD_VALUE;
    if (f->type == CF_INT) *(int *)dst = (int)v; else *(double *)dst = v;
    return CFG_OK;
}

/* CONFIG.TXT strips the blanks around a value, so one with blanks at an end is written in quotes.
 * Quotes around anything else stay part of the value. */
static bool blank_ends(const char *s, size_t n)
{
    while (n >= 2 && s[0] == '"' && s[n - 1] == '"') { s++; n -= 2; }
    return n && (s[0] == ' ' || s[n - 1] == ' ');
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
    if (vl >= 2 && val[0] == '"' && val[vl - 1] == '"' && blank_ends(val + 1, vl - 2)) {
        val[vl - 1] = 0;
        return cfg_set(c, key, val + 1) == CFG_OK;
    }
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
#define PUT_KV(k) PUT(blank_ends(v, strlen(v)) ? "%s=\"%s\"\n" : "%s=%s\n", k, v)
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
            PUT_KV(f->key);
        }
        old += nl ? n + 1 : n;
    }
    for (size_t i = 0; i < cfg_nfields; i++) {
        if (done[i]) continue;
        cfg_get(c, &cfg_fields[i], v, sizeof v, false);
        cfg_get(&def, &cfg_fields[i], d, sizeof d, false);
        if (strcmp(v, d)) PUT_KV(cfg_fields[i].key);
    }
#undef PUT
#undef PUT_KV
    return o;
}
