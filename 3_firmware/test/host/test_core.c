#include <math.h>
#include <stdio.h>
#include <string.h>
#include "core.h"
#include "vectors.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void test_fixture(void)
{
    int fc_seen = 0;
    for (int i = 0; i < NVEC; i++) {
        const vec_t *t = &VEC[i];
        /* by name: jolt's fixture numbers its rows as they stood when it was made */
        const pf_query_t *q = NULL;
        for (size_t k = 0; k < profile_meb.nqueries && !q; k++)
            if (!strcmp(profile_meb.queries[k].vals[0].name, t->e[0].name)) q = &profile_meb.queries[k];
        CHECK(q != NULL, "vector %d: %s is not in the profile", i, t->e[0].name);
        if (!q) continue;
        isotp_rx_t rx; isotp_rx_reset(&rx);
        int r = ISOTP_MORE;
        for (int f = 0; f < t->nframes; f++) {
            r = isotp_rx_feed(&rx, t->f[f], t->fl[f]);
            if (r == ISOTP_SEND_FC) fc_seen++;
        }
        const uint8_t *pl = NULL; size_t pn = 0;
        int ok = (r == ISOTP_DONE) && uds_check(rx.buf, rx.len, q->req, &pl, &pn) == UDS_OK;
        CHECK(t->nexp == q->nvals, "vector %d: %d values expected, profile has %d", i, t->nexp, q->nvals);
        for (int k = 0; k < t->nexp && k < q->nvals; k++) {
            double v = 0; bool has = ok && pf_decode(&q->vals[k], pl, pn, &v);
            CHECK(!strcmp(t->e[k].name, q->vals[k].name), "vector %d name %s vs %s", i, t->e[k].name, q->vals[k].name);
            if (t->e[k].rounded == 2) continue;
            if (t->e[k].rounded == 1 && has) v = round(v * 1000) / 1000;
            if (t->e[k].isnull) CHECK(!has, "vector %d %s: expected null, got %g", i, t->e[k].name, v);
            else CHECK(has && fabs(v - t->e[k].v) <= 1e-9 * fmax(1, fabs(t->e[k].v)), "vector %d %s: expected %.10g, got %s %.10g", i, t->e[k].name, t->e[k].v, has ? "" : "null", v);
        }
    }
    CHECK(fc_seen > 0, "no multi-frame vector seen");
    printf("fixture: %d vectors, %d of them needed flow control\n", NVEC, fc_seen);
}

static void test_gps(void)
{
    const pf_query_t *q = NULL;
    for (size_t k = 0; k < profile_meb.nqueries; k++) if (!strcmp(profile_meb.queries[k].vals[0].name, "gps_lat")) q = &profile_meb.queries[k];
    CHECK(q && q->nvals == 2 && q->req[1] == 0x24 && q->req[2] == 0x30 && !strcmp(profile_meb.addrs[q->addr].name, "OCU"), "GPS query from jolt's profile");
    if (!q) return;
    /* the OCU's answer as jolt documents it: two 14-byte NUL-padded strings and two trailing bytes */
    uint8_t pl[30] = { 0 };
    memcpy(pl, "9\xB0" "10'50.2\"E", 11);
    memcpy(pl + 14, "48\xB0" "46'33.6\"N", 12);
    pl[28] = 0x01; pl[29] = 0x02;
    double lat = 0, lon = 0;
    CHECK(pf_decode(&q->vals[0], pl, sizeof pl, &lat) && pf_decode(&q->vals[1], pl, sizeof pl, &lon), "GPS decodes");
    CHECK(fabs(lat - (48 + 46 / 60.0 + 33.6 / 3600)) < 1e-9 && fabs(lon - (9 + 10 / 60.0 + 50.2 / 3600)) < 1e-9, "GPS value %.7f %.7f", lat, lon);
    memcpy(pl + 14, "48\xB0" "46'33.6\"S", 12);
    memcpy(pl, "9\xB0" "10'50.2\"W", 11);
    CHECK(pf_decode(&q->vals[0], pl, sizeof pl, &lat) && lat < -48 && pf_decode(&q->vals[1], pl, sizeof pl, &lon) && lon < -9, "south and west are negative");
    uint8_t none[30] = { 0 };
    CHECK(!pf_decode(&q->vals[0], none, sizeof none, &lat), "no fix: empty strings");
    memcpy(none, "0\xB0" "0'0.0\"E", 8); memcpy(none + 14, "0\xB0" "0'0.0\"N", 8);
    CHECK(!pf_decode(&q->vals[0], none, sizeof none, &lat), "0/0 is no fix");
    memcpy(pl, "9\xB0" "61'50.2\"E", 11);
    CHECK(!pf_decode(&q->vals[0], pl, sizeof pl, &lat), "minutes >= 60: no longitude, so no fix");
    char buf[64]; size_t n = lp_field_prec(buf, sizeof buf, 0, "gps_lat", 48.776, 6);
    CHECK(n && !strcmp(buf, "gps_lat=48.776"), "6 decimals, trailing zeros cut: %s", buf);
}

static void test_isotp(void)
{
    uint8_t f[8]; const uint8_t req[3] = {0x22, 0x02, 0x8C};
    isotp_build_single(f, req, 3, 0x55);
    const uint8_t want[8] = {0x03, 0x22, 0x02, 0x8C, 0x55, 0x55, 0x55, 0x55};
    CHECK(!memcmp(f, want, 8), "single frame");
    isotp_build_fc(f, 0x55);
    CHECK(f[0] == 0x30 && f[1] == 0 && f[2] == 0 && f[7] == 0x55, "flow control");
    /* wrong sequence number is an error, a stray consecutive frame is ignored */
    isotp_rx_t rx; isotp_rx_reset(&rx);
    const uint8_t cf[8] = {0x21, 1, 2, 3, 4, 5, 6, 7};
    CHECK(isotp_rx_feed(&rx, cf, 8) == ISOTP_MORE, "stray CF");
    const uint8_t ff[8] = {0x10, 0x0A, 0x62, 0x1E, 0x3D, 1, 2, 3};
    CHECK(isotp_rx_feed(&rx, ff, 8) == ISOTP_SEND_FC, "FF");
    const uint8_t bad[8] = {0x22, 4, 5, 6, 7, 0, 0, 0};
    CHECK(isotp_rx_feed(&rx, bad, 8) == ISOTP_ERR, "sequence error");
    /* negative responses */
    const uint8_t pend[3] = {0x7F, 0x22, 0x78}, neg[3] = {0x7F, 0x22, 0x31};
    const uint8_t *p; size_t n;
    CHECK(uds_check(pend, 3, req, &p, &n) == UDS_PENDING, "pending");
    CHECK(uds_check(neg, 3, req, &p, &n) == UDS_NEGATIVE, "negative");
    /* the confirmed answer from the car: 04 62 02 8C B4 -> 72.0 % gross, 73.4 % display */
    const uint8_t car[8] = {0x04, 0x62, 0x02, 0x8C, 0xB4};
    isotp_rx_reset(&rx);
    CHECK(isotp_rx_feed(&rx, car, 5) == ISOTP_DONE && uds_check(rx.buf, rx.len, req, &p, &n) == UDS_OK, "car SF");
    const pf_query_t *sq = profile_meb.queries; while (!sq->required) sq++;
    double raw; CHECK(pf_decode(&sq->vals[0], p, n, &raw) && raw == 180, "soc raw");
    CHECK(fabs(meb_soc_bms(raw) - 72.0) < 1e-9 && fabs(meb_soc_hmi(72.0) - 73.426) < 1e-3, "soc conversion");
}

static void test_time(void)
{
    CHECK(http_date_parse("Wed, 11 Nov 2026 13:14:15 GMT") == 1794402855LL, "date %lld", (long long)http_date_parse("Wed, 11 Nov 2026 13:14:15 GMT"));
    CHECK(http_date_parse("Thu, 29 Feb 2024 00:00:00 GMT") == 1709164800LL, "leap day");
    CHECK(http_date_parse("garbage") == -1, "garbage date");
    sync_pt_t p[2] = {{1000, 1700000000000LL}, {101000, 1700000101000LL}};   /* device clock 1 % slow */
    int64_t u;
    CHECK(!timefix_map(p, 0, 5, &u), "no points");
    CHECK(timefix_map(p, 1, 500, &u) && u == 1699999999500LL, "single point");
    CHECK(timefix_map(p, 2, 51000, &u) && u == 1700000050500LL, "interpolation %lld", (long long)u);
    CHECK(timefix_map(p, 2, 201000, &u) && u == 1700000201000LL, "after last");
}

static void test_text(void)
{
    char b[64]; size_t n = 0;
    n = lp_field(b, sizeof b, n, "a", 73.4260); n = lp_field(b, sizeof b, n, "b", 5); n = lp_field(b, sizeof b, n, "c", -0.0001);
    n = lp_field_int(b, sizeof b, n, "d", 42);
    CHECK(!strcmp(b, "a=73.426,b=5,c=0,d=42i"), "fields: %s", b);
    char t[32]; lp_escape_tag(t, sizeof t, "ID Buzz,1");
    CHECK(!strcmp(t, "ID\\ Buzz\\,1"), "tag: %s", t);
    sync_pt_t p[1] = {{0, 1700000000000LL}};
    char o[128];
    CHECK(line_to_lp("S 5000 soc_pct=73.4,speed_kmh=50\n", "idbuzz", p, 1, o, sizeof o) && !strcmp(o, "signals,vehicle=idbuzz soc_pct=73.4,speed_kmh=50 1700000005000\n"), "lp: %s", o);
    CHECK(line_to_lp("T 0 duration_s=5i", "x", p, 1, o, sizeof o) && !strncmp(o, "trips,vehicle=x ", 16), "trip lp");
    CHECK(line_to_lp("X 0 a=1", "x", p, 1, o, sizeof o) == 0 && line_to_lp("S abc", "x", p, 1, o, sizeof o) == 0 && line_to_lp("S 12 ", "x", p, 1, o, sizeof o) == 0, "bad lines");
    CHECK(line_to_lp("S 5 a=1", "x", p, 0, o, sizeof o) == 0, "no sync");
}

static void test_cfg(void)
{
    cfg_t c; cfg_defaults(&c);
    CHECK(cfg_line(&c, "# comment") && cfg_line(&c, "") && cfg_line(&c, "wifi1_ssid = Zuhause 5G\r\n") && cfg_line(&c, "wifi1_pass=ge=heim"), "cfg lines");
    CHECK(cfg_line(&c, "influx_url=https://influx.example.org/") && cfg_line(&c, "v_awake=13.2") && cfg_line(&c, "can_pad=0xAA"), "cfg lines 2");
    CHECK(!cfg_line(&c, "nonsense=1") && !cfg_line(&c, "no equals"), "unknown key");
    CHECK(!strcmp(c.wifi_ssid[0], "Zuhause 5G") && !strcmp(c.wifi_pass[0], "ge=heim") && !strcmp(c.influx_url, "https://influx.example.org") && c.v_awake == 13.2 && c.can_pad == 0xAA, "cfg values");

    CHECK(cfg_set(&c, "interval_s", "0") == CFG_BAD_VALUE && c.interval_s == 5, "out of range keeps the old value");
    CHECK(cfg_set(&c, "interval_s", "7x") == CFG_BAD_VALUE && cfg_set(&c, "interval_s", "") == CFG_BAD_VALUE, "incomplete number");
    CHECK(cfg_set(&c, "v_awake", "12.8") == CFG_OK && c.v_awake == 12.8, "real value");
    CHECK(cfg_set(&c, "vehicle", "") == CFG_BAD_VALUE && cfg_set(&c, "wifi2_ssid", "") == CFG_OK, "required string");
    char longv[80]; memset(longv, 'x', sizeof longv - 1); longv[sizeof longv - 1] = 0;
    CHECK(cfg_set(&c, "wifi1_pass", longv) == CFG_BAD_VALUE && !strcmp(c.wifi_pass[0], "ge=heim"), "too long is refused, not cut");
    CHECK(cfg_set(&c, "ble_name", "a\tb") == CFG_BAD_VALUE, "control characters");
    CHECK(cfg_set(&c, "foo", "1") == CFG_UNKNOWN, "unknown key");
    CHECK(cfg_set(&c, "jolt_token", "ab\"c") == CFG_BAD_VALUE && cfg_set(&c, "jolt_token", "Xy_-09") == CFG_OK, "jolt token goes into JSON unescaped");
    CHECK(cfg_set(&c, "jolt_url", "https://jolt.example.org//") == CFG_OK && !strcmp(c.jolt_url, "https://jolt.example.org"), "url slash");

    char v[64];
    cfg_get(&c, cfg_find("wifi1_pass"), v, sizeof v, true);
    CHECK(!strcmp(v, "***"), "secret redacted: %s", v);
    cfg_get(&c, cfg_find("wifi3_pass"), v, sizeof v, true);
    CHECK(!strcmp(v, ""), "empty secret reads empty: %s", v);
    cfg_get(&c, cfg_find("can_pad"), v, sizeof v, false);
    CHECK(!strcmp(v, "0xAA"), "pad as hex: %s", v);

    /* every field survives a write and a read back */
    cfg_t a; cfg_defaults(&a);
    cfg_set(&a, "wifi4_ssid", "Hotspot"); cfg_set(&a, "influx_token", "apiv3_x=y"); cfg_set(&a, "v_awake", "13.35");
    cfg_set(&a, "ble_pin", "4711"); cfg_set(&a, "can_pad", "0"); cfg_set(&a, "ble", "0");
    const char *old = "# Kommentar\r\nwifi1_ssid=Alt\r\nfoo=bar\r\ninterval_s=9\r\ninterval_s=10\r\n\r\n# Ende";
    cfg_set(&a, "wifi1_ssid", "Neu");
    char out[2048];
    size_t n = cfg_rewrite(&a, old, out, sizeof out);
    CHECK(n > 0 && !strncmp(out, "# Kommentar\nwifi1_ssid=Neu\nfoo=bar\ninterval_s=5\n\n# Ende\n", 54), "rewrite keeps comments and order:\n%s", out);
    CHECK(strstr(out, "wifi4_ssid=Hotspot\n") && strstr(out, "v_awake=13.35\n") && strstr(out, "ble=0\n") && !strstr(out, "trip_gap_s="), "appends only what differs:\n%s", out);
    cfg_t b; cfg_defaults(&b);
    for (char *l = strtok(out, "\n"); l; l = strtok(NULL, "\n")) cfg_line(&b, l);
    CHECK(!memcmp(&a, &b, sizeof a), "read back equals what was written");
    CHECK(cfg_rewrite(&a, old, out, 20) == 0, "too small a buffer reports 0");
}

static sample_t smp(int64_t t, double speed, double cur, double soc, double odo, double dis, double chg)
{
    sample_t x = {0};
    x.dev_ms = t; x.has_speed = x.has_current = x.has_voltage = x.has_soc = x.has_odo = x.has_dis = x.has_chg = true;
    x.speed = speed; x.current_a = cur; x.voltage_v = 400; x.soc = soc; x.odo = odo; x.dis_kwh = dis; x.chg_kwh = chg;
    return x;
}

static void test_sessions(void)
{
    sess_t s; sess_init(&s, 300);
    char o[640]; size_t n; int64_t t = 0; int trips = 0, charges = 0; char trip[640] = "", charge[640] = "";
    #define FEED(x) do { sample_t _x = (x); while ((n = sess_feed(&s, &_x, o, sizeof o))) { if (o[0] == 'T') { trips++; strcpy(trip, o); } else { charges++; strcpy(charge, o); } } } while (0)
    /* 20 min drive: 20 km, 4 kWh out, 0.5 kWh recuperated, 80 -> 75 % */
    /* the car's GPS has its first fix only after ten rounds */
    for (int i = 0; i <= 240; i++, t += 5000) {
        sample_t x = smp(t, 60, -30, 80 - i * 5.0 / 240, 1000 + i * 20.0 / 240, 100 + i * 4.0 / 240, 50 + i * 0.5 / 240);
        if (i >= 10) { x.has_gps = true; x.lat = 48 + i * 0.001; x.lon = 9.123456; }
        FEED(x);
    }
    CHECK(sess_busy(&s, t), "busy while driving");
    /* short stop at a traffic light does not end it */
    for (int i = 0; i < 12; i++, t += 5000) FEED(smp(t, 0, -2, 75, 1020, 104, 50.5));
    CHECK(trips == 0, "trip ended at a traffic light");
    /* plug in: charge at 100 A x 400 V = 40 kW for 30 min, 20 kWh, 75 -> 100 % */
    for (int i = 0; i <= 360; i++, t += 5000) {
        sample_t x = smp(t, 0, 100, 75 + i * 25.0 / 360, 1020, 104, 50.5 + i * 20.0 / 360);
        x.has_gps = true; x.lat = 48.24; x.lon = 9.123456;     /* parked where the trip ended */
        FEED(x);
    }
    CHECK(trips == 1 && charges == 0, "trip must end when charging begins (%d/%d)", trips, charges);
    CHECK(strstr(trip, "distance_km=20") && strstr(trip, "energy_kwh=3.5") && strstr(trip, "recup_kwh=0.5") && strstr(trip, "kwh_per_100km=17.5") && strstr(trip, "soc_start=80") && !strncmp(trip, "T 0 ", 4), "trip line: %s", trip);
    CHECK(strstr(trip, "lat_start=48.01,lon_start=9.123456,lat_end=48.24,lon_end=9.123456"), "trip positions: %s", trip);
    /* charge ends, car parked */
    for (int i = 0; i < 40; i++, t += 5000) FEED(smp(t, 0, -1, 100, 1020, 104, 70.5));
    CHECK(charges == 1, "charge must end when the current stays away");
    CHECK(strstr(charge, "power_max_kw=40") && strstr(charge, "dc=1i") && strstr(charge, "soc_end=100") && strstr(charge, "energy_kwh=19.9"), "charge line: %s", charge);
    CHECK(strstr(charge, "lat=48.24,lon=9.123456"), "charge position: %s", charge);
    CHECK(!sess_busy(&s, t), "idle after the charge");
    /* a drive cut off by sleep is closed by flush */
    for (int i = 0; i < 30; i++, t += 5000) FEED(smp(t, 30, -20, 99, 1020 + i * 0.05, 104 + i * 0.01, 70.5));
    char peek[640];
    CHECK(sess_peek(&s, peek, sizeof peek) && peek[0] == 'T', "peek sees the running trip");
    n = sess_flush(&s, o, sizeof o);
    CHECK(n && o[0] == 'T' && !strcmp(o, peek) && sess_flush(&s, o, sizeof o) == 0, "flush (same line as peek)");
    CHECK(sess_peek(&s, peek, sizeof peek) == 0, "nothing to peek after the flush");
}

static void test_ring(void)
{
    char buf[16]; ring_t r = { buf, sizeof buf, 0, 0 };
    CHECK(ring_put(&r, "aaaa") && ring_put(&r, "bbbb") && ring_put(&r, "cccc") && r.len == 15, "three lines fit");
    CHECK(ring_put(&r, "dd") && r.len == 13 && !memcmp(buf, "bbbb\ncccc\ndd\n", 13) && r.gone == 5, "full: the oldest line goes");
    uint64_t sent = r.gone + 10;                     /* an upload took bbbb and cccc ... */
    CHECK(ring_put(&r, "eeeeeeee") && !memcmp(buf, "dd\neeeeeeee\n", 12) && r.gone == 15, "... while two more lines arrived");
    ring_drop(&r, sent);
    CHECK(r.len == 12 && r.gone == 15, "what was sent is already gone: nothing else dropped");
    ring_drop(&r, r.gone + 3);
    CHECK(r.len == 9 && !memcmp(buf, "eeeeeeee\n", 9), "drop after an upload");
    CHECK(!ring_put(&r, "0123456789abcdef") && r.len == 9, "a line larger than the buffer is refused");
    CHECK(ring_put(&r, "0123456789abcde") && r.len == 16 && r.gone == 27, "a line of exactly cap empties the rest");
}

int main(void)
{
    test_ring();
    test_fixture(); test_gps(); test_isotp(); test_time(); test_text(); test_cfg(); test_sessions();
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
