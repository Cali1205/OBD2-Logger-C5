#include "v2x.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "core.h"

static int32_t be32(const uint8_t *p) { return (int32_t)((uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]); }

static bool has_snap(const uint8_t *p, size_t o)
{
    return p[o] == 0xAA && p[o + 1] == 0xAA && p[o + 2] == 0x03 && !p[o + 3] && !p[o + 4] && !p[o + 5];
}

/* ---------------------------------------------------------------- UPER bit reader */
typedef struct { const uint8_t *b; size_t nbits, pos; } bits_t;

static int64_t rd(bits_t *r, int n)
{
    int64_t v = 0;
    for (int i = 0; i < n; i++, r->pos++)
        v = v << 1 | (r->pos < r->nbits ? (r->b[r->pos / 8] >> (7 - r->pos % 8)) & 1 : 0);
    return v;
}
static void skip(bits_t *r, int n) { r->pos += (size_t)n; }
/* constrained whole number: ceil(log2(hi - lo + 1)) bits */
static int64_t rdc(bits_t *r, int64_t lo, int64_t hi)
{
    int n = 0;
    while (((int64_t)1 << n) < hi - lo + 1) n++;
    return lo + rd(r, n);
}

/* CAM (EN 302 637-2 v1.4, CDD v1.3) behind the 6-byte ITS PDU header. Fills what the HF container has. */
static void cam_parse(const uint8_t *pdu, size_t n, v2x_msg_t *m)
{
    if (n < 6 || pdu[0] < 1 || pdu[0] > 2 || pdu[1] != 2) return;
    bits_t r = { pdu + 6, (n - 6) * 8, 0 };
    skip(&r, 16 + 1);                                     /* generationDeltaTime, extension marker */
    int lf = (int)rd(&r, 1);
    skip(&r, 1 + 1);                                      /* specialVehicle present, BasicContainer extension */
    m->station_type = (int)rd(&r, 8);
    skip(&r, 31 + 32 + 36);                               /* lat, lon (the GN header has them too), ellipse */
    int64_t alt = rdc(&r, -100000, 800001); skip(&r, 4);
    if (alt != 800001) m->alt_m = alt / 100.0;
    if (rd(&r, 1) || rd(&r, 1)) return;                   /* HF: extension / not a vehicle (roadside unit) */
    int acc_ctl = (int)rd(&r, 1), lane = (int)rd(&r, 1), steer = (int)rd(&r, 1), lat_acc = (int)rd(&r, 1),
        vert_acc = (int)rd(&r, 1), perf = (int)rd(&r, 1), toll = (int)rd(&r, 1);
    skip(&r, 12 + 7 + 14 + 7);                            /* heading, speed: taken from the GN header */
    m->drive_dir = (int)rd(&r, 2);
    skip(&r, 10 + 3 + 6);                                 /* length, its confidence, width */
    int64_t a = rdc(&r, -160, 161); skip(&r, 7);
    double acc_long = a != 161 ? a / 10.0 : NAN;
    int64_t c = rdc(&r, -1023, 1023); skip(&r, 3 + 1 + 2);   /* curvature, confidence, calculation mode */
    double curv = c != 1023 ? c / 10000.0 : NAN;
    int64_t y = rdc(&r, -32766, 32767); skip(&r, 4);
    double yaw = y != 32767 ? y / 100.0 : NAN;
    int ctl = acc_ctl ? (int)rd(&r, 7) : -1;
    if (lane) rdc(&r, -1, 14);
    double sw = NAN, la = NAN, va = NAN;
    if (steer) { int64_t v = rdc(&r, -511, 512); skip(&r, 7); if (v != 512) sw = v * 1.5; }
    if (lat_acc) { int64_t v = rdc(&r, -160, 161); skip(&r, 7); if (v != 161) la = v / 10.0; }
    if (vert_acc) { int64_t v = rdc(&r, -160, 161); skip(&r, 7); if (v != 161) va = v / 10.0; }
    if (perf) skip(&r, 3);
    if (r.pos > r.nbits) return;                          /* cut short: none of it is trustworthy */
    m->cam = true;
    m->acc_long = acc_long; m->curvature = curv; m->yaw_dps = yaw; m->accel_ctl = ctl;
    m->steer_deg = sw; m->acc_lat = la; m->acc_vert = va;
    if (toll || !lf || rd(&r, 1)) return;                 /* low-frequency container: role, lights */
    skip(&r, 4);
    int lights = (int)rd(&r, 8);
    if (r.pos <= r.nbits) m->lights = lights;
}

bool v2x_decode(const uint8_t *p, size_t n, v2x_msg_t *m)
{
    static const size_t hdr_len[] = { 24, 26, 30, 32 };
    memset(m, 0, sizeof *m);
    m->heading_deg = m->alt_m = m->acc_long = m->acc_lat = m->acc_vert = m->yaw_dps = m->curvature = m->steer_deg = NAN;
    m->station_type = m->drive_dir = m->accel_ctl = m->lights = -1;
    for (size_t h = 0; h < sizeof hdr_len / sizeof hdr_len[0]; h++) {
        size_t hl = hdr_len[h];
        if (n < hl + 8 + 4 + 8 || !has_snap(p, hl) || (p[hl + 6] << 8 | p[hl + 7]) != V2X_ETHERTYPE) continue;
        size_t basic = hl + 8, common = basic + 4;
        m->secured = (p[basic] & 0x0F) == 2;
        if (m->secured) {
            /* the inner common header sits a few bytes into the 1609.2 envelope: NH 0..2, HT 4..6, length 1..999 */
            size_t end = common + 20, o = common;
            for (; o < end && o + 8 <= n; o++) {
                unsigned plen = (unsigned)p[o + 4] << 8 | p[o + 5];
                if ((p[o] >> 4) <= 2 && (p[o + 1] >> 4) >= 4 && (p[o + 1] >> 4) <= 6 && plen >= 1 && plen <= 999) break;
            }
            if (o >= end || o + 8 > n) continue;
            common = o;
        }
        int ht = p[common + 1] >> 4, hst = p[common + 1] & 0x0F;
        static const int ext_len[] = { 28, 4, 48, 56, 44, 28, 36 };  /* by header type; SHB/TSB 28 */
        size_t ext = (size_t)(ht >= 0 && ht <= 6 ? ext_len[ht] : 28);
        size_t pos = common + 8 + ((ht == 5 && hst == 0) ? 0 : 4);   /* SHB: position first, others: sequence number first */
        size_t btp = common + 8 + ext;
        if (n < btp + 4 || n < pos + 24) continue;
        memcpy(m->mac, p + 10, 6);
        m->tst = (uint32_t)be32(p + pos + 8);
        double lat = be32(p + pos + 12) / 1e7, lon = be32(p + pos + 16) / 1e7;
        uint32_t ph = (uint32_t)be32(p + pos + 20);
        int sp = (int)(ph >> 16 & 0x7FFF);
        if (sp >= 0x4000) sp -= 0x8000;
        m->has_pos = lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180 && (lat != 0 || lon != 0);
        if (m->has_pos) {
            m->lat = lat; m->lon = lon; m->speed_kmh = sp * 0.036;
            if ((ph & 0xFFFF) <= 3600) m->heading_deg = (ph & 0xFFFF) / 10.0;
        }
        m->port = (uint16_t)(p[btp] << 8 | p[btp + 1]);
        if (m->port == V2X_PORT_CAM) cam_parse(p + btp + 4, n - btp - 4, m);
        return true;
    }
    return false;
}

/* ---------------------------------------------------------------- the own car */
static double dist_m(double la1, double lo1, double la2, double lo2)
{
    double dy = (la2 - la1) * 111195.0, dx = (lo2 - lo1) * 111195.0 * cos(la1 * 0.017453292519943295);
    return sqrt(dx * dx + dy * dy);
}

static void take(v2x_ego_t *e, const v2x_msg_t *m, int64_t now)
{
    memcpy(e->mac, m->mac, 6); e->lat = m->lat; e->lon = m->lon; e->kmh = m->speed_kmh; e->t_ms = now;
    e->cand = false;
}

#define EGO_LOST_MS 10000     /* the car sends at least once a second; ten seconds of silence: start over */
#define EGO_QUIET_MS 2500     /* a pseudonym change: the old address has been silent this long */
bool v2x_ego_feed(v2x_ego_t *e, const v2x_msg_t *m, int64_t now, double car_lat, double car_lon, double car_kmh)
{
    if (!m->has_pos) return false;
    if (e->locked && now - e->t_ms > EGO_LOST_MS) e->locked = e->cand = false;
    if (e->locked && !memcmp(m->mac, e->mac, 6)) { take(e, m, now); return true; }
    if (e->locked) {
        bool same = e->cand && !memcmp(m->mac, e->cand_mac, 6);
        if (!same) {
            /* in reach of where the own car was last heard (room for GNSS jitter); of several, the nearest */
            double d = dist_m(e->lat, e->lon, m->lat, m->lon), reach = 25 + e->kmh / 3.6 * (now - e->t_ms) / 1000.0;
            if (d > reach || fabs(m->speed_kmh - e->kmh) > 20 || (e->cand && d >= e->cand_d)) return false;
            e->cand = true; memcpy(e->cand_mac, m->mac, 6); e->cand_n = 0; e->cand_d = d;
        }
        e->cand_n++;
        if (now - e->t_ms < EGO_QUIET_MS || e->cand_n < 2) return false;
        e->changes++;
        take(e, m, now);
        return true;
    }
    if (isnan(car_lat) || isnan(car_lon) || dist_m(car_lat, car_lon, m->lat, m->lon) > 60) return false;
    if (!isnan(car_kmh) && fabs(car_kmh - m->speed_kmh) > 15) return false;
    e->locked = true; e->locks++;
    take(e, m, now);
    return true;
}

/* Three recorded days: the own car is at -57 dBm, 97 % above -68; others beyond 80 m never came above -70. So one
 * passing by is that loud over 160 m at most. */
#define OWN_DBM (-68)
#define AWAY_M 250
#define JUMP_M 100              /* between two messages: a position that was wrong until now */
bool v2x_drove_off(v2x_park_t *p, const v2x_msg_t *m, int rssi)
{
    if (!m->has_pos || rssi < OWN_DBM) return false;
    size_t i = 0;
    while (i < 3 && memcmp(p->way[i].mac, m->mac, 6)) i++;
    v2x_way_t w = p->way[i];
    if (memcmp(w.mac, m->mac, 6) || dist_m(w.lat, w.lon, m->lat, m->lon) > JUMP_M) {
        w = (v2x_way_t){ .lat0 = m->lat, .lon0 = m->lon };
        memcpy(w.mac, m->mac, 6);
    }
    w.lat = m->lat; w.lon = m->lon;
    bool off = m->speed_kmh >= 10 && dist_m(w.lat0, w.lon0, m->lat, m->lon) > AWAY_M && ++w.n >= 5;
    memmove(p->way + 1, p->way, i * sizeof w);
    p->way[0] = w;
    return off;
}

size_t v2x_line(const v2x_msg_t *m, int64_t dev_ms, char *out, size_t cap)
{
    int w = snprintf(out, cap, "V %lld ", (long long)dev_ms);
    if (w < 0 || (size_t)w >= cap) return 0;
    size_t n0 = (size_t)w, n = 0;
    char *f = out + n0; size_t fc = cap - n0;
    n = lp_field_prec(f, fc, n, "lat", m->lat, 7);
    n = lp_field_prec(f, fc, n, "lon", m->lon, 7);
    n = lp_field_prec(f, fc, n, "speed_kmh", m->speed_kmh, 2);
    if (!isnan(m->heading_deg)) n = lp_field_prec(f, fc, n, "heading_deg", m->heading_deg, 1);
    if (!isnan(m->alt_m)) n = lp_field_prec(f, fc, n, "alt_m", m->alt_m, 2);
    if (!isnan(m->acc_long)) n = lp_field_prec(f, fc, n, "acc_long", m->acc_long, 1);
    if (!isnan(m->acc_lat)) n = lp_field_prec(f, fc, n, "acc_lat", m->acc_lat, 1);
    if (!isnan(m->acc_vert)) n = lp_field_prec(f, fc, n, "acc_vert", m->acc_vert, 1);
    if (!isnan(m->yaw_dps)) n = lp_field_prec(f, fc, n, "yaw_dps", m->yaw_dps, 2);
    if (!isnan(m->curvature)) n = lp_field_prec(f, fc, n, "curvature", m->curvature, 4);
    if (!isnan(m->steer_deg)) n = lp_field_prec(f, fc, n, "steer_deg", m->steer_deg, 1);
    if (m->accel_ctl >= 0) n = lp_field(f, fc, n, "accel_ctl", m->accel_ctl);
    if (m->lights >= 0) n = lp_field(f, fc, n, "lights", m->lights);
    if (m->drive_dir >= 0 && m->drive_dir <= 1) n = lp_field(f, fc, n, "reverse", m->drive_dir);
    n = lp_field(f, fc, n, "tst", m->tst);
    return n0 + n + 1 < cap ? n0 + n : 0;
}
