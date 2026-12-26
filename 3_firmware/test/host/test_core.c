#include <math.h>
#include <stdio.h>
#include <stdlib.h>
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
            if (t->e[k].rounded == 1 && has) v = floor(v * 1000 + 0.5) / 1000;      /* as JavaScript rounds */
            const pf_val_t *pv = &q->vals[k];
            bool ff = ok && pv->decode == PF_LINEAR && !pv->sign && !pv->has_mask && pv->len && pn >= (size_t)pv->first + pv->len;
            for (int j = 0; ff && j < pv->len; j++) ff = pl[pv->first + j] == 0xFF;
            if (ff) { CHECK(!has, "vector %d %s: all FF must be no value, got %g", i, t->e[k].name, v); continue; }   /* jolt keeps them */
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
    CHECK(q && q->nvals == 3 && q->req[1] == 0x24 && q->req[2] == 0x30 && !strcmp(profile_meb.addrs[q->addr].name, "OCU"), "GPS query from jolt's profile");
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
    /* the car's answer format with an example position: ellipsoid 961 - 501 = 460 m */
    static const uint8_t car[30] = { 0x39, 0xB0, 0x31, 0x30, 0x27, 0x35, 0x30, 0x2E, 0x32, 0x22, 0x45, 0, 0, 0,
        0x34, 0x38, 0xB0, 0x34, 0x36, 0x27, 0x33, 0x33, 0x2E, 0x36, 0x22, 0x4E, 0, 0, 0x03, 0xC1 };
    double alt = 0, geoid = geoid_height_m(48.776, 9.181);
    CHECK(geoid > 46 && geoid < 50, "EGM96 geoid in Swabia is ~48 m: %.1f", geoid);
    CHECK(pf_decode(&q->vals[2], car, sizeof car, &alt) && fabs(alt - (460 - geoid)) < 0.01, "altitude above sea level %.1f", alt);
    CHECK(fabs(geoid_height_m(-90, -180)) < 40 && fabs(geoid_height_m(90, 359.9) - 14) < 1, "grid edges");
    uint8_t nofix[30]; memcpy(nofix, car, 28); nofix[28] = nofix[29] = 0;
    CHECK(!pf_decode(&q->vals[2], nofix, sizeof nofix, &alt) && !pf_decode(&q->vals[2], car, 29, &alt), "no altitude: 0 or short answer");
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
    for (size_t k = 0; k < profile_meb.nqueries; k++) if (!strcmp(profile_meb.queries[k].vals[0].name, "odometer_km")) {
        const uint8_t ff[3] = {0xFF, 0xFF, 0xFF}, km[3] = {0x00, 0xF7, 0x40};
        double o;
        CHECK(!pf_decode(&profile_meb.queries[k].vals[0], ff, 3, &o), "FF FF FF is no odometer reading");
        CHECK(pf_decode(&profile_meb.queries[k].vals[0], km, 3, &o) && o == 63296, "odometer 63296 km");
    }
}

static void test_time(void)
{
    CHECK(http_date_parse("Wed, 11 Nov 2026 13:14:15 GMT") == 1794402855LL, "date %lld", (long long)http_date_parse("Wed, 11 Nov 2026 13:14:15 GMT"));
    CHECK(http_date_parse("Thu, 29 Feb 2024 00:00:00 GMT") == 1709164800LL, "leap day");
    CHECK(http_date_parse("garbage") == -1, "garbage date");
    static const uint8_t car[] = { 0x01, 0x1A, 0x0C, 0x09, 0x06, 0x26, 0x35 };   /* sniffed: 2026-12-09 06:38:53 UTC */
    CHECK(meb_car_utc_ms(car, sizeof car) == 1796798333500LL, "car time %lld", (long long)meb_car_utc_ms(car, sizeof car));
    static const uint8_t unset[] = { 0x00, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00 };
    CHECK(meb_car_utc_ms(unset, sizeof unset) == -1 && meb_car_utc_ms(car, 6) == -1, "car time unset or short");
    static const uint8_t waking[] = { 0x01, 0xE2, 0x01, 0x01, 0x00, 0x00, 0x13 };   /* OCU just woke: 2226-01-01 00:00:19 */
    CHECK(meb_car_utc_ms(waking, sizeof waking) == -1, "car time of a waking OCU");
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
    CHECK(line_to_lp("U 0 batches=3i,ms=900i", "x", p, 1, o, sizeof o) && !strncmp(o, "uploads,vehicle=x batches=3i,ms=900i ", 37), "upload lp: %s", o);
    CHECK(line_to_lp("X 0 a=1", "x", p, 1, o, sizeof o) == 0 && line_to_lp("S abc", "x", p, 1, o, sizeof o) == 0 && line_to_lp("S 12 ", "x", p, 1, o, sizeof o) == 0, "bad lines");
    CHECK(line_to_lp("S 5 a=1", "x", p, 0, o, sizeof o) == 0, "no sync");
    CHECK(line_to_lp("S 5 a=1\xff\n", "x", p, 1, o, sizeof o) == 0 && line_to_lp("S 5 a=1\x01" "b=2", "x", p, 1, o, sizeof o) == 0, "a damaged line");
    CHECK(line_to_lp("S 5 a=1\r\n", "B\xc3\xbcssle", p, 1, o, sizeof o) && !strncmp(o, "signals,vehicle=B\xc3\xbcssle a=1 ", 28), "a UTF-8 vehicle tag is fine: %s", o);

    n = lp_field(b, 16, 0, "a", 1);
    CHECK(lp_field(b, 16, n, "a_long_name_here", 2) == n && !strcmp(b, "a=1"), "no half field left: %s", b);
    CHECK(lp_field_int(b, 16, n, "a_long_name_here", 2) == n && !strcmp(b, "a=1"), "no half integer left: %s", b);
    lp_escape_tag(t, sizeof t, "car\\");
    CHECK(!strcmp(t, "car_"), "trailing backslash: %s", t);
    lp_escape_tag(t, sizeof t, "a\\b\\\\");
    CHECK(!strcmp(t, "a\\b__"), "only those at the end: %s", t);
    url_encode(t, sizeof t, "my db&x=1/\xc3\xa4");
    CHECK(!strcmp(t, "my%20db%26x%3D1%2F%C3%A4"), "url: %s", t);
    url_encode(t, sizeof t, "car_logs-2.x~");
    CHECK(!strcmp(t, "car_logs-2.x~"), "url unchanged: %s", t);
    url_encode(t, 5, "a b");
    CHECK(!strcmp(t, "a%20"), "url cut at a whole escape: %s", t);
    #define SCAN(seen, s) influx_scan(seen, s, strlen(s))
    size_t yes = SCAN(0, "{\"error\":\"partial write of line protocol occurred\",\"data\":[]}");
    size_t late = SCAN(SCAN(0, "{\"data\":[{\"original_line\":\"a ppar\"}],\"error\":\"parti"), "al write of line protocol\"}");
    size_t no = SCAN(0, "{\"error\":\"invalid database name\"}");
    CHECK(influx_written(204, 0, "") && influx_written(400, yes, "") && influx_written(400, late, "") && !influx_written(400, no, "") &&
          !influx_written(400, 0, "") && !influx_written(401, yes, "") && !influx_written(-1, 0, ""), "which answers finish a batch");
    CHECK(influx_written(400, 0, "{\"error\":\"parsing failed for write_lp endpoint\"") && !influx_written(500, 0, "parsing failed"), "a batch without a good line");
    CHECK(influx_written(400, SCAN(0, "ppartial write"), ""), "a repeated first letter");
    #undef SCAN
}

static void test_up(void)
{
    /* the example in PROTOCOL.md */
    const char *body = "signals,vehicle=idbuzz soc_raw=180,voltage_v=398.5 1766740000000\n"
                       "cam,vehicle=idbuzz speed=13.9 1766740000400\n", *line;
    size_t n, pos = 0, lines = 0, sum = 0, len = strlen(body);
    while (up_next(body, len, &pos, &line, &n)) { lines++; sum += n + 1; CHECK(n && !memchr(line, '\n', n), "a line without its end"); }
    CHECK(lines == 2 && sum == 109 && up_bytes(body, len) == 109, "%u lines, %u bytes, %u", (unsigned)lines, (unsigned)sum, (unsigned)up_bytes(body, len));
    pos = 0;                                                             /* jolt's JSON has no '\n': it gets one */
    CHECK(up_next("{}", 2, &pos, &line, &n) && n == 2 && !up_next("{}", 2, &pos, &line, &n) && up_bytes("{}", 2) == 3, "a body of one line");
    char t[8] = "old"; int st = 0;
    CHECK(up_reply("17 204", 17, &st, t, sizeof t) && st == 204 && !t[0], "no text: %d '%s'", st, t);
    CHECK(up_reply("17 -2 other server", 17, &st, t, sizeof t) && st == -2 && !strcmp(t, "other s"), "negative, cut: %d '%s'", st, t);
    st = 5;
    CHECK(!up_reply("16 204", 17, &st, t, sizeof t) && !up_reply("170 204", 17, &st, t, sizeof t) && !up_reply("17", 17, &st, t, sizeof t) &&
          !up_reply("17 ok", 17, &st, t, sizeof t) && !up_reply("17 204x", 17, &st, t, sizeof t) && !up_reply("", 0, &st, t, sizeof t) && st == 5,
          "another id or no status is no answer");
}

static void test_cfg_blanks(void)
{
    static const char *vals[] = { " leading", "trailing ", " both ", "\"quoted\"", "\" quoted \"", "\"\"", "\"", "a \"b\"", "plain" };
    for (size_t i = 0; i < sizeof vals / sizeof vals[0]; i++) {
        cfg_t a, b; cfg_defaults(&a); cfg_defaults(&b);
        char out[2048];
        CHECK(cfg_set(&a, "wifi1_pass", vals[i]) == CFG_OK && cfg_rewrite(&a, "wifi1_pass=x\r\n", out, sizeof out), "write [%s]", vals[i]);
        for (char *l = strtok(out, "\n"); l; l = strtok(NULL, "\n")) cfg_line(&b, l);
        CHECK(!strcmp(b.wifi_pass[0], vals[i]), "[%s] read back as [%s]", vals[i], b.wifi_pass[0]);
    }
    cfg_t c; cfg_defaults(&c);
    CHECK(cfg_line(&c, "wifi1_ssid = Home \r\n") && !strcmp(c.wifi_ssid[0], "Home"), "hand-written: trimmed");
    CHECK(cfg_line(&c, "wifi1_ssid = \" Home \" \r\n") && !strcmp(c.wifi_ssid[0], " Home "), "quoted blanks");
    CHECK(cfg_line(&c, "wifi1_pass=\"abc\"") && !strcmp(c.wifi_pass[0], "\"abc\""), "other quotes stay");
    char out[256];
    CHECK(cfg_rewrite(&c, "wifi1_ssid=x", out, sizeof out) && !strncmp(out, "wifi1_ssid=\" Home \"\n", 20) &&
          strstr(out, "wifi1_pass=\"abc\"\n"), "quotes only where needed:\n%s", out);
}

/* sync points: utc = T0 + dev within one life of an epoch number */
#define T0 1800000000000LL
static bool is_waiting(void *ctx, uint16_t epoch) { return (*(const uint32_t *)ctx >> epoch) & 1; }

static void test_syncs(void)
{
    sync_pt_t p[4]; size_t n = 0;
    n = sync_pt_line(p, n, 4, 0x01A, "01A,1000,1800000001000\n");
    n = sync_pt_line(p, n, 4, 0x01A, "01B,2000,1800000002000\n");
    n = sync_pt_line(p, n, 4, 0x01A, "01A,3000\n");
    CHECK(n == 1 && p[0].dev_ms == 1000 && p[0].utc_ms == T0 + 1000, "lines of this epoch only");
    n = sync_pt_add(p, n, 4, 500000, T0 + 500000);
    n = sync_pt_add(p, n, 4, 499000, T0 + 499400);
    CHECK(n == 2 && p[1].dev_ms == 500000, "a late writer changes nothing");
    for (int i = 6; i <= 9; i++) n = sync_pt_add(p, n, 4, i * 100000, T0 + i * 100000);
    CHECK(n == 4 && p[0].dev_ms == 1000 && p[1].dev_ms == 700000 && p[3].dev_ms == 900000, "full: first and newest stay");
    n = sync_pt_add(p, n, 4, 2000, T0 + 86400000);
    CHECK(n == 1 && p[0].dev_ms == 2000 && p[0].utc_ms == T0 + 86400000, "the epoch number used again: start over");

    nsync_t s[4]; size_t k = 0;
    uint32_t waiting = 1u << 1 | 1u << 3;
    #define ADD(e, d) sync_list_add(s, &k, 4, (e), (d), T0 + (e) * 100000000LL + (d), is_waiting, &waiting)
    CHECK(ADD(1, 10) && ADD(2, 10) && ADD(3, 10) && !ADD(3, 10) && !ADD(3, 5) && k == 3, "nothing new is not added");
    CHECK(ADD(4, 10) && ADD(5, 10) && k == 4 && s[0].epoch == 1 && s[1].epoch == 3 && s[3].epoch == 5, "one with nothing waiting goes first");
    waiting = 0x3E;                                   /* 1..5 wait */
    CHECK(ADD(6, 10) && s[0].epoch == 3 && s[3].epoch == 6, "all waiting: the oldest");
    CHECK(ADD(6, 20) && s[0].epoch == 4 && k == 4, "epoch 6 has nothing waiting yet, but is the one being added");
    waiting = 0x7E;
    CHECK(ADD(6, 30) && s[0].epoch == 4 && s[1].epoch == 5 && s[2].dev == 10 && s[3].dev == 30, "thinned: first and newest of the biggest");
    CHECK(sync_list_points(s, k, 6, p, 4) == 2 && p[0].dev_ms == 10 && p[1].dev_ms == 30, "points of one epoch");
    CHECK(sync_list_add(s, &k, 4, 6, 7, T0, is_waiting, &waiting) && k == 3 && s[2].epoch == 6 && s[2].dev == 7, "epoch used again: its old points go");
    #undef ADD
}

static void test_dtc(void)
{
    const uint8_t req[3] = { 0x19, 0x02, 0x0D }, ok[] = { 0x59, 0x02, 0xFF, 0x0A, 0x1F, 0x00, 0x08, 0xC1, 0x01, 0x00, 0x09, 0x12, 0x34 };
    const uint8_t neg[] = { 0x7F, 0x19, 0x31 }, pend[] = { 0x7F, 0x19, 0x78 }, other[] = { 0x59, 0x04, 0x0D };
    const uint8_t *p; size_t n; uint32_t code; uint8_t st;
    CHECK(uds_check(ok, sizeof ok, req, &p, &n) == UDS_OK && p == ok + 3 && n == 10, "19 02: the third byte is the mask, not an echo");
    CHECK(uds_check(ok, 3, req, &p, &n) == UDS_OK && n == 0 && !uds_dtc(p, n, 0, &code, &st), "no codes");
    CHECK(uds_check(neg, 3, req, &p, &n) == UDS_NEGATIVE && uds_check(pend, 3, req, &p, &n) == UDS_PENDING, "refused, pending");
    CHECK(uds_check(other, 3, req, &p, &n) == UDS_MISMATCH, "another sub-function");
    const uint8_t r22[3] = { 0x22, 0x02, 0x8C }, wrong[] = { 0x62, 0x02, 0x8D, 0x01 };
    CHECK(uds_check(wrong, sizeof wrong, r22, &p, &n) == UDS_MISMATCH, "22: the identifier still has to match");
    CHECK(uds_dtc(ok + 3, 10, 0, &code, &st) && code == 0x0A1F00 && st == 0x08, "first: %06X %02X", (unsigned)code, st);
    CHECK(uds_dtc(ok + 3, 10, 1, &code, &st) && code == 0xC10100 && st == 0x09, "second");
    CHECK(!uds_dtc(ok + 3, 10, 2, &code, &st), "an incomplete record is ignored");
}

static void test_status(void)
{
    logger_status_t s = { .state = "active", .vbat = 14.234, .pending = true, .ssid = "My \"AP\"", .upload_s = 12, .jolt_s = -1,
        .uptime_s = 3600, .rounds = 7, .fw = "1.2", .heap = 17000, .pairing = false, .vehicle = "a\\b\n", .card = true,
        .trip_s = 60, .charge_s = -1, .wifi_err = "", .store = "card",
        .buf_pct = -1, .lost = 3, .upload_err = "HTTP 400: {\"error\"", .reset = "power-on" };
    char o[600];
    const char *want = "{\"state\":\"active\",\"vbat\":14.23,\"pending\":true,\"wifi\":\"My \\\"AP\\\"\",\"upload_s\":12,\"jolt_s\":-1,"
        "\"uptime_s\":3600,\"rounds\":7,\"fw\":\"1.2\",\"heap\":17000,\"pairing\":false,\"vehicle\":\"a\\\\b\\u000a\",\"card\":true,"
        "\"trip_s\":60,\"charge_s\":-1,\"wifi_err\":\"\",\"store\":\"card\","
        "\"buf_pct\":-1,\"lost\":3,\"upload_err\":\"HTTP 400: {\\\"error\\\"\",\"reset\":\"power-on\"}";
    CHECK(status_json(o, sizeof o, &s) == strlen(want) && !strcmp(o, want), "status: %s", o);
    CHECK(status_json(o, 40, &s) == 0, "too small");
    CHECK(json_str(o, 10, "abcdefgh") == 3 && !strcmp(o, "abc") && json_str(o, 0, "x") == 0, "cut: %s", o);
}

static void test_kept(void)
{
    char v[64];
    const char *word, *body; int64_t ago;
    size_t n = kept_format(v, sizeof v, 0x100A, "T 5000 duration_s=60i");
    CHECK(n && !strcmp(v, "00A T 5000 duration_s=60i"), "kept: %s", v);
    CHECK(kept_parse(v, n + 1, 10, 65000, &word, &body, &ago) && !strcmp(word, "trip") && !strcmp(body, "5000 duration_s=60i") && ago == 60, "this power-on");
    CHECK(kept_parse(v, n + 1, 11, 65000, &word, &body, &ago) && ago == -1, "another power-on");
    CHECK(kept_parse(v, n + 1, 10, 4000, &word, &body, &ago) && ago == -1, "not yet by this clock");
    v[4] = 'C';
    CHECK(kept_parse(v, n + 1, 10, 65000, &word, &body, &ago) && !strcmp(word, "charge"), "charge");
    v[4] = 'S';
    CHECK(!kept_parse(v, n + 1, 10, 0, &word, &body, &ago) && !kept_parse("00A T ", 6, 10, 0, &word, &body, &ago), "not a summary");
}

static void test_kept_utc(void)
{
    char l[80] = "T 5000 duration_s=60i";
    kept_add_utc(l, sizeof l, 0);
    CHECK(!strcmp(l, "T 5000 duration_s=60i"), "time unknown: %s", l);
    kept_add_utc(l, sizeof l, 1800000000000LL);
    CHECK(!strcmp(l, "T 5000 duration_s=60i,start_utc_s=1800000005i"), "added: %s", l);
    kept_strip_utc(l);
    CHECK(!strcmp(l, "T 5000 duration_s=60i"), "stripped: %s", l);
    kept_strip_utc(l);
    CHECK(!strcmp(l, "T 5000 duration_s=60i"), "nothing to strip: %s", l);
    char s[30] = "T 5000 duration_s=60i";
    kept_add_utc(s, sizeof s, 1800000000000LL);
    CHECK(!strcmp(s, "T 5000 duration_s=60i"), "no room, no half field: %s", s);
}

static void test_round(void)
{
    sample_t x = { 0 };
    double soc = -1;
    round_value(&x, &soc, "cell_v_max", 4.1);
    CHECK(soc == -1 && !x.has_speed && x.lat == 0, "other values do not count");
    round_value(&x, &soc, "gps_lat", 48.1);
    CHECK(x.lat == 48.1 && !x.has_gps && x.dev_ms == 0, "latitude alone is no fix");
    static const char *names[] = { "gps_lon", "speed_kmh", "current_a", "voltage_v", "odometer_km", "discharge_kwh", "charged_kwh", "outside_temp_c", "soc_raw" };
    static const double vals[] = { 9.1, 50, -20, 400, 1234, 100, 50, 7, 180 };
    for (size_t i = 0; i < sizeof vals / sizeof vals[0]; i++) round_value(&x, &soc, names[i], vals[i]);
    CHECK(x.has_gps && x.lon == 9.1 && x.has_speed && x.speed == 50 && x.has_current && x.current_a == -20 && x.has_voltage && x.voltage_v == 400 &&
          x.has_odo && x.odo == 1234 && x.has_dis && x.dis_kwh == 100 && x.has_chg && x.chg_kwh == 50 && x.has_temp && x.outside_c == 7 && soc == 180, "mapped");
    char l[200] = "soc_raw=180";
    size_t n = round_derived(l, sizeof l, strlen(l), &x, soc);
    CHECK(n == strlen(l) && x.has_soc && !strcmp(l, "soc_raw=180,soc_bms_pct=72,soc_pct=73.426,power_kw=-8"), "derived: %s", l);
}

/* ---- reading: a simulated car. What a query gets depends only on the query and the round, so a round must come
 * out the same whether a unit is asked one by one or for several values at once. */
enum { TAKES, REFUSES, IGNORES, ONLY_FIRST, SWAPS, LEAVES_OUT, A_BYTE_MORE, A_BYTE_LESS, LATE, NMODES };
static struct { uint32_t seed, round; int mode; unsigned asked, frames; bool bad; } car;      /* mode: all units, or NMODES: each its own, changing */

static uint32_t mix(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t h = (a + 1) * 2654435761u ^ (b + 1) * 2246822519u ^ (c + 1) * 3266489917u;
    h = (h ^ h >> 15) * 2246822519u; h = (h ^ h >> 13) * 3266489917u;
    return h ^ h >> 16;
}

/* query q in this round: Q_OK and n bytes of data, or why not */
static int car_value(size_t q, uint8_t *d, size_t *n)
{
    const pf_query_t *pq = &profile_meb.queries[q];
    uint32_t kind = car.seed ? mix(car.seed, q, 1) % 12 : 9, now = mix(car.seed + 77, q, car.round), extra = mix(car.seed, q, 2) % 4;
    if (pq->required) { if (car.seed && now % 9 == 0) return now & 16 ? Q_NO_ANSWER : Q_NEGATIVE; }     /* asleep */
    else if (kind == 0) return Q_NO_ANSWER;
    else if (kind == 1) return Q_NEGATIVE;
    else if (kind == 2 && now % 3) return now & 16 ? Q_NO_ANSWER : Q_NEGATIVE;                            /* now and then */
    else if (kind == 3 && car.round / 40 % 2) return Q_TX_FAILED;                                         /* a while */
    if (kind == 4) extra = now % 4;                                                                       /* its length changes */
    *n = extra;
    for (uint8_t v = 0; v < pq->nvals; v++) {
        size_t need = pq->vals[v].decode ? 30 : (size_t)pq->vals[v].first + pq->vals[v].len;
        if (*n < need + extra) *n = need + extra;
    }
    double x;
    for (uint32_t t = 0; t < 200; t++) {                                                                  /* something plausible, mostly */
        for (size_t i = 0; i < *n; i++) d[i] = (uint8_t)(mix(now, (uint32_t)i, t) >> (t % 3 * 4));
        if (pq->vals[0].decode) { memset(d, 0, *n); memcpy(d, "9\xB0" "10'50.2\"E", 11); memcpy(d + 14, "48\xB0" "46'33.6\"N", 12); }
        if (pf_decode(&pq->vals[0], d, *n, &x)) break;
    }
    return Q_OK;
}

static int car_ask(const pf_addr_t *a, const uint8_t *req, uint8_t n, const uint8_t **pl, size_t *pn)
{
    static uint8_t resp[300], late[300];
    static size_t nlate;                                                          /* an answer that comes when the next request is out */
    size_t k = (n - 1u) / 2, len = 0, unit = (size_t)(a - profile_meb.addrs), id[3] = { 0 };
    int mode = car.mode < NMODES ? car.mode : (int)(mix(car.seed, (uint32_t)unit, 1000 + car.round / 30) % NMODES), first = Q_OK;
    if (n != 3 && n != 5 && n != 7) { car.bad = true; return Q_NO_ANSWER; }
    car.asked++; car.frames++;
    resp[len++] = 0x62;
    for (size_t i = 0; i < k; i++) {
        size_t w = k > 1 && mode == SWAPS && i ? k - i : i;                       /* the others in the wrong order */
        while (id[i] < profile_meb.nqueries && (profile_meb.queries[id[i]].addr != unit || memcmp(profile_meb.queries[id[i]].req + 1, req + 1 + 2 * w, 2))) id[i]++;
        if (id[i] == profile_meb.nqueries) { car.bad = true; return Q_NO_ANSWER; }  /* another unit's */
        uint8_t d[64]; size_t dn = 0;
        int r = car_value(id[i], d, &dn);
        if (!i) first = r;
        if (k > 1 && i && ((mode == LEAVES_OUT && i == k - 1) || mode == ONLY_FIRST)) continue;
        if (r != Q_OK) continue;                                                  /* a unit leaves out what it cannot give */
        memcpy(resp + len, req + 1 + 2 * w, 2); memcpy(resp + len + 2, d, dn); len += 2 + dn;
    }
    size_t was = nlate; nlate = 0;
    if (k == 1 && was && uds_check(late, was, req, pl, pn) == UDS_OK) return Q_OK;
    if (k == 1 && first != Q_OK) return first;
    if (k > 1 && (mode == REFUSES || len == 1)) return Q_NEGATIVE;
    if (k > 1 && mode == LATE) memcpy(late, resp, nlate = len);
    if (k > 1 && (mode == IGNORES || mode == LATE)) return Q_NO_ANSWER;
    if (k > 1 && mode == A_BYTE_MORE) resp[len++] = 0;
    if (k > 1 && mode == A_BYTE_LESS) len--;
    car.frames += len <= 7 ? 1 : 2 + (unsigned)(len - 6 + 6) / 7;
    return uds_check(resp, len, req, pl, pn) == UDS_OK ? Q_OK : Q_NO_ANSWER;      /* anything else is waited out */
}

/* the same round with every value asked on its own, as the logger did it before */
static int round_alone(uint8_t *fail, bool *dropped, uint32_t round, char *line, size_t cap, char *miss, size_t mcap, sample_t *x)
{
    size_t n = 0, mn = 0;
    int answered = 0;
    double soc_raw = -1;
    bool awake = false, early[PF_QUERIES] = { false };
    line[0] = miss[0] = 0;
    for (size_t qi = 0; qi < profile_meb.nqueries; qi++) {
        const pf_query_t *q = &profile_meb.queries[qi];
        if ((dropped[qi] && round % 12 != 0) || (q->rarely && round % q->rarely != 0)) continue;
        const uint8_t *pl; size_t pn;
        int r = car_ask(&profile_meb.addrs[q->addr], q->req, 3, &pl, &pn);
        if (r != Q_OK) {
            if (r == Q_NEGATIVE) answered++;
            if (q->required) { miss[0] = 0; return answered; }
            if (!awake) early[qi] = true;
            else if (!dropped[qi] && ++fail[qi] >= 3) dropped[qi] = true;
            if (mn < mcap - 64) mn += (size_t)sprintf(miss + mn, "%s%s=%s%s", mn ? "," : "", q->vals[0].name,
                                                      r == Q_NEGATIVE ? "refused" : r == Q_TX_FAILED ? "txfail" : "none", dropped[qi] ? "-dropped" : "");
            continue;
        }
        answered++; fail[qi] = 0; dropped[qi] = false;
        if (q->required) {
            awake = true;
            for (size_t i = 0; i < qi; i++) if (early[i] && !dropped[i] && ++fail[i] >= 3) dropped[i] = true;
        }
        for (uint8_t k = 0; k < q->nvals; k++) {
            double v;
            if (!pf_decode(&q->vals[k], pl, pn, &v)) continue;
            n = lp_field_prec(line, cap, n, q->vals[k].name, v, q->vals[k].put > 3 ? q->vals[k].put : 3);
            round_value(x, &soc_raw, q->vals[k].name, v);
        }
    }
    if (soc_raw >= 0) round_derived(line, cap, n, x, soc_raw);
    return answered;
}

static int by_text(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static size_t fields(char *line, char **f)                                        /* sorted: the order in the line does not matter */
{
    size_t n = 0;
    for (char *t = strtok(line, ","); t; t = strtok(NULL, ",")) f[n++] = t;
    qsort(f, n, sizeof *f, by_text);
    return n;
}

static void test_round_read(void)
{
    static char l1[4600], l2[4600], m1[700], m2[700], c1[4600], c2[4600];
    char *f1[300], *f2[300];
    size_t longest = 0, values = 0;
    for (size_t i = 0; i < profile_meb.nqueries; i++) {
        const pf_query_t *q = &profile_meb.queries[i];
        CHECK(q->req[0] == 0x22 && q->addr < profile_meb.naddrs, "query %u", (unsigned)i);
        for (size_t j = 0; j < i; j++) CHECK(q->addr != profile_meb.queries[j].addr || memcmp(q->req, profile_meb.queries[j].req, 3), "query %u is %u again", (unsigned)i, (unsigned)j);
    }
    for (uint32_t seed = 0; seed < 60; seed++) for (int mode = 0; mode <= NMODES; mode++) {
        round_t r;
        uint8_t fail[PF_QUERIES] = { 0 };
        bool dropped[PF_QUERIES] = { false };
        unsigned asked[2] = { 0 }, frames[2] = { 0 };
        memset(&r, 0, sizeof r);
        for (uint32_t round = 0; round < 280; round++) {
            sample_t x1, x2;
            memset(&x1, 0, sizeof x1); memset(&x2, 0, sizeof x2);
            car.seed = seed; car.round = round; car.mode = mode;
            car.asked = car.frames = 0;
            int a1 = round_alone(fail, dropped, round, l1, sizeof l1, m1, sizeof m1, &x1);
            asked[0] += car.asked; frames[0] += car.frames; car.asked = car.frames = 0;
            int a2 = round_read(&r, round, car_ask, l2, sizeof l2, m2, sizeof m2, &x2);
            asked[1] += car.asked; frames[1] += car.frames;
            if (strlen(l1) > longest) longest = strlen(l1);
            strcpy(c1, l1); strcpy(c2, l2);
            size_t n1 = fields(l1, f1), n2 = fields(l2, f2);
            bool same = n1 == n2;
            for (size_t i = 0; same && i < n1; i++) same = !strcmp(f1[i], f2[i]);
            values += n1;
            CHECK(same, "seed %u mode %d round %u: values\n one by one: %s\n together:   %s", seed, mode, round, c1, c2);
            CHECK(!strcmp(m1, m2), "seed %u mode %d round %u: missing\n one by one: %s\n together:   %s", seed, mode, round, m1, m2);
            CHECK(!car.bad, "seed %u mode %d round %u: a request no unit understands", seed, mode, round);
            CHECK(a1 == a2 && !memcmp(&x1, &x2, sizeof x1), "seed %u mode %d round %u: answered %d, %d", seed, mode, round, a1, a2);
            size_t i = 0;
            while (i < profile_meb.nqueries && r.q[i].dropped == dropped[i] && r.q[i].fail == fail[i]) i++;
            CHECK(i == profile_meb.nqueries, "seed %u mode %d round %u: query %u given up or not", seed, mode, round, (unsigned)i);
        }
        if (!seed && mode <= IGNORES) printf("280 rounds, a unit that %s several identifiers: %u requests, %u frames; one by one %u, %u\n",
                                             mode == TAKES ? "takes" : mode == REFUSES ? "refuses" : "ignores", asked[1], frames[1], asked[0], frames[0]);
        if (!seed && mode == TAKES) CHECK(asked[1] * 2 < asked[0] && frames[1] < frames[0], "no gain");
        CHECK(asked[1] <= asked[0] + 280 / 12 * profile_meb.naddrs * (mode == NMODES ? 3 : 1) + 8, "seed %u mode %d: %u requests instead of %u", seed, mode, asked[1], asked[0]);
    }
    CHECK(longest < sizeof l1 - 200, "longest line %u", (unsigned)longest);
    printf("reading compared: %u values, longest line %u\n", (unsigned)values, (unsigned)longest);
}

static void test_jolt(void)
{
    report_t r = { .lat = 48.1, .lon = 9.1, .soc = 73.44, .speed = 50, .temp = 7, .has_speed = true, .has_temp = true };
    char b[400];
    const char *want = "{\"token\":\"abc\",\"format\":\"jolt\",\"lat\":48.100000,\"lon\":9.100000,\"soc\":73.4,"
                       "\"speed_kmh\":50.0,\"outside_temp_c\":7.0,\"charges\":false}";
    CHECK(jolt_body(b, sizeof b, "abc", &r) == strlen(want) && !strcmp(b, want), "jolt: %s", b);
    r.speed = 501; r.temp = -90; r.charging = true;
    CHECK(jolt_body(b, sizeof b, "abc", &r) && !strstr(b, "speed") && !strstr(b, "temp") && strstr(b, "\"charges\":true}"), "out of range is left out: %s", b);
    CHECK(jolt_body(b, 40, "abc", &r) == 0, "too small");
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
    CHECK(cfg_line(&c, "ble_pin=012345") && c.ble_pin == 12345 && cfg_line(&c, "ble_pin=098765") && c.ble_pin == 98765, "PIN with a leading zero");
    cfg_get(&c, cfg_find("can_pad"), v, sizeof v, false);
    CHECK(!strcmp(v, "0xAA"), "pad as hex: %s", v);

    /* every field survives a write and a read back */
    cfg_t a; cfg_defaults(&a);
    cfg_set(&a, "wifi4_ssid", "Hotspot"); cfg_set(&a, "influx_token", "apiv3_x=y"); cfg_set(&a, "v_awake", "13.35");
    cfg_set(&a, "ble_pin", "4711"); cfg_set(&a, "can_pad", "0"); cfg_set(&a, "ble", "0"); cfg_set(&a, "car2x", "1");
    CHECK(cfg_set(&a, "car2x", "2") == CFG_BAD_VALUE && a.car2x == 1, "car2x is 0 or 1");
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
    /* a drive cut off by sleep is closed by flush */
    for (int i = 0; i < 30; i++, t += 5000) FEED(smp(t, 30, -20, 99, 1020 + i * 0.05, 104 + i * 0.01, 70.5));
    char peek[640];
    CHECK(sess_peek(&s, peek, sizeof peek) && peek[0] == 'T', "peek sees the running trip");
    n = sess_flush(&s, o, sizeof o);
    CHECK(n && o[0] == 'T' && !strcmp(o, peek) && sess_flush(&s, o, sizeof o) == 0, "flush (same line as peek)");
    CHECK(sess_peek(&s, peek, sizeof peek) == 0, "nothing to peek after the flush");
}

/* 5 s rounds: 100 rounds up in steps of 2 m, 50 down with a jitter of one step, then ten seconds of rolling */
static void test_climb_and_recup(void)
{
    sess_t s; sess_init(&s, 300);
    char o[640]; int64_t t = 0; double alt = 400;
    for (int i = 0; i < 150; i++, t += 5000) {
        bool up = i < 100;
        sample_t x = smp(t, 50, up ? -60 : 240, 80, 1000 + i * 0.07, 100, 50);    /* uphill 24 kW out, downhill 96 kW in */
        alt += up ? 2 : -4;
        x.has_alt = x.has_aux = x.has_torque = true; x.aux_kw = 0.4; x.torque_nm = up ? 60 : -210;
        x.alt = alt + (i % 2 && !up ? 2 : 0);
        x.has_rpm = i % 6 == 0; x.rpm = 50 * 95.74;
        sess_feed(&s, &x, o, sizeof o);
    }
    for (int i = 0; i < 20; i++, t += 5000) {                       /* parked: the position drifts */
        sample_t x = smp(t, 0, -1, 80, 1010.5, 100, 50);
        x.has_alt = true; x.alt = i % 2 ? 380 : 420;
        sess_feed(&s, &x, o, sizeof o);
    }
    CHECK(sess_flush(&s, o, sizeof o), "trip line");
    int up = -1, down = -1; double eff = -1;
    char *p = strstr(o, "climb_m="), *q = strstr(o, "recup_eff_pct=");
    if (p) sscanf(p, "climb_m=%d,descent_m=%d", &up, &down);
    if (q) sscanf(q, "recup_eff_pct=%lf", &eff);
    CHECK(abs(up - 198) <= 3 && abs(down - 200) <= 6, "climb %d, descent %d: %s", up, down, o);
    CHECK(fabs(eff - 100 * 96.4 / (210 * 50 * 95.74 * 2 * 3.14159265 / 60000)) < 0.1, "recuperation %.2f", eff);
    /* the longest line there is still fits its buffer (trips.c: 600 with the date for the app) */
    sample_t x = smp(1LL << 40, 188.888, 333.333, 88.888, 888888.888, 88888.888, 88888.888);
    x.has_gps = x.has_alt = x.has_temp = true; x.lat = -48.888888; x.lon = -118.888888; x.outside_c = -18.888; x.alt = 8888;
    sess_init(&s, 300);
    s.trip = (sess_acc_t){ .active = true, .has_soc = true, .soc0 = 88.888, .has_odo = true, .odo0 = 1000.123, .has_dis = true, .dis0 = 1.111,
                           .has_chg = true, .chg0 = 1.111, .has_gps = true, .lat0 = -48.888888, .lon0 = -118.888888, .up_m = 88888, .down_m = 88888,
                           .rpm_sum = 95.74, .rpm_kmh = 1, .brake_kw = 8.8, .brake_nmkmh = 1000, .brake_n = 99 };
    sess_feed(&s, &x, o, sizeof o);
    size_t n = sess_peek(&s, o, sizeof o);
    CHECK(n && n < 560 && strstr(o, "recup_eff_pct=") && strstr(o, "outside_temp_c="), "longest trip line %u: %s", (unsigned)n, o);
}

/* Is the car asked? Rounds as recorded: what the car says while driving, at a traffic light, after switching off. */
static int64_t say_ms;
static sample_t say(double speed, double gear, double aux, double mode)      /* NAN: no answer */
{
    sample_t x = { .dev_ms = say_ms += 5000, .has_soc = !isnan(mode), .has_mode = !isnan(mode), .has_speed = !isnan(speed),
                   .has_gear = !isnan(gear), .has_aux = !isnan(aux), .speed = speed, .gear = gear, .aux_kw = aux, .mode = mode };
    return x;
}

static int asked;                                    /* rounds until the asking ends, at most n */
static use_act_t rounds(use_t *u, int n, double speed, double gear, double aux, double mode)
{
    use_act_t a = USE_ASK;
    for (asked = 0; asked < n && a != USE_STOP; asked++) {
        sample_t x = say(speed, asked % 2 ? gear : NAN, aux, mode);
        a = use_feed(u, &x);
    }
    return a;
}

static void test_use(void)
{
    enum { D = 5, R = 7, P = 8 };
    use_t u, d, w; use_init(&u, say_ms, 300, 300);
    #define FROM(x) (u = x, u.since = say_ms)
    CHECK(rounds(&u, 20, NAN, P, 0, 0) == USE_WAIT, "asks for a while before the car is on");
    CHECK(rounds(&u, 20, 0, P, 0.3, 1) == USE_WAIT, "low consumers while it starts");
    CHECK(rounds(&u, 100, 60, D, 0.2, 1) == USE_ASK, "driving, with little for the consumers");
    CHECK(rounds(&u, 200, 0, D, 0.2, 1) == USE_ASK, "a long jam, with little for the consumers");
    d = u;                                           /* here every drive below begins */
    CHECK(rounds(&u, 59, 0, P, 2.9, 1) == USE_ASK, "waiting in P with the car on");
    CHECK(rounds(&u, 20, 60, D, 1, 1) == USE_ASK, "and on");
    w = u;
    CHECK(rounds(&u, 9, 0, P, 0.2, 1) == USE_STOP && asked == 2, "switched off: %d rounds", asked);
    FROM(w);
    CHECK(rounds(&u, 1, 0, P, 25.4, 1) == USE_AGAIN && rounds(&u, 9, 0, P, 0.2, 1) == USE_STOP && asked == 1, "the moment of switching off");
    FROM(w);
    CHECK(rounds(&u, 900, 0, P, 2.9, 1) == USE_STOP && asked <= 63, "P for more than quiet_after_s: %d rounds", asked);
    FROM(w); rounds(&u, 2, 0, P, 2, 1);
    CHECK(rounds(&u, 9, NAN, P, NAN, 1) == USE_STOP && asked == 2, "speed gone in P: %d rounds", asked);
    FROM(w); rounds(&u, 2, 0, P, 2, 1);
    CHECK(rounds(&u, 9, 0, P, 0.2, 4) == USE_STOP && asked == 2, "charging: %d rounds", asked);
    FROM(w); rounds(&u, 2, 0, P, 2, 1);
    CHECK(rounds(&u, 9, NAN, NAN, NAN, NAN) == USE_STOP && asked == 2, "silent in P: %d rounds", asked);
    FROM(w); rounds(&u, 2, 0, P, 2, 1);
    CHECK(rounds(&u, 1, NAN, P, NAN, 1) == USE_AGAIN && rounds(&u, 3, 0, P, 2, 1) == USE_ASK && !u.off, "one lost answer ends nothing");
    FROM(d);
    CHECK(rounds(&u, 5, NAN, NAN, NAN, NAN) == USE_WAIT && rounds(&u, 9, NAN, NAN, NAN, NAN) == USE_STOP, "silent at a traffic light");
    FROM(d); rounds(&u, 3, 60, D, 1, 1);
    CHECK(rounds(&u, 5, NAN, NAN, NAN, NAN) == USE_WAIT && rounds(&u, 9, NAN, NAN, NAN, NAN) == USE_STOP, "silent while driving");
    FROM(d); rounds(&u, 3, 60, D, 1, 1);
    CHECK(rounds(&u, 9, NAN, NAN, 0, 0) == USE_STOP && asked == 2, "off right after driving: %d rounds", asked);
    FROM(d);
    CHECK(rounds(&u, 9, 0, P, 0.2, 1) == USE_STOP && asked == 2, "off, the last gear read was D: %d rounds", asked);
    FROM(d);
    CHECK(rounds(&u, 1, 0, D, 0.2, 1) == USE_AGAIN, "a jam, the gear not in every round ...");
    FROM(d);
    CHECK(rounds(&u, 2, 0, D, 0.2, 1) == USE_ASK && !u.off, "... but in the next one");
    FROM(d);
    CHECK(rounds(&u, 9, 0, NAN, NAN, 1) == USE_STOP && asked == 2, "standing, gear and consumers silent: %d rounds", asked);
    FROM(d);
    CHECK(rounds(&u, 200, 0, D, NAN, 1) == USE_ASK, "a jam, only the consumers silent");
    FROM(d); rounds(&u, 3, 60, D, 1, 1);
    CHECK(rounds(&u, 50, NAN, D, 1, 1) == USE_ASK && rounds(&u, 3, 60, D, 1, 1) == USE_ASK, "no speed while driving");
    use_init(&u, say_ms, 4, 300);
    CHECK(rounds(&u, 99, NAN, P, 0, 0) == USE_STOP && asked <= 2, "12 V up, but the car is not on: %d rounds", asked);
    use_init(&u, say_ms, 300, 300);
    CHECK(rounds(&u, 99, 0, P, 0.2, 4) == USE_STOP && asked == 2, "started while charging: %d rounds", asked);
    use_init(&u, say_ms, 300, 300); rounds(&u, 10, 0, P, 2, 1);
    CHECK(rounds(&u, 99, NAN, P, 0, 0) == USE_STOP && asked == 2, "opened, not driven, off again: %d rounds", asked);
    use_init(&u, say_ms, 300, 300);                       /* a car whose gear is not known */
    rounds(&u, 20, 60, NAN, 1, 1);
    CHECK(rounds(&u, 9, 0, NAN, 0.2, 1) == USE_STOP && asked == 2, "gear unknown: %d rounds", asked);
}

static void test_ring(void)
{
    char buf[16]; ring_t r = { buf, sizeof buf, 0, 0, 0 };
    CHECK(ring_put(&r, "aaaa") && ring_put(&r, "bbbb") && ring_put(&r, "cccc") && r.len == 15, "three lines fit");
    CHECK(ring_put(&r, "dd") && r.len == 13 && !memcmp(buf, "bbbb\ncccc\ndd\n", 13) && r.gone == 5, "full: the oldest line goes");
    CHECK(r.dropped == 1, "and is counted");
    uint64_t sent = r.gone + 10;                     /* an upload took bbbb and cccc ... */
    CHECK(ring_put(&r, "eeeeeeee") && !memcmp(buf, "dd\neeeeeeee\n", 12) && r.gone == 15, "... while two more lines arrived");
    ring_drop(&r, sent);
    CHECK(r.len == 12 && r.gone == 15, "what was sent is already gone: nothing else dropped");
    ring_drop(&r, r.gone + 3);
    CHECK(r.len == 9 && !memcmp(buf, "eeeeeeee\n", 9), "drop after an upload");
    CHECK(!ring_put(&r, "0123456789abcdef") && r.len == 9, "a line larger than the buffer is refused");
    CHECK(ring_put(&r, "0123456789abcde") && r.len == 16 && r.gone == 27, "a line of exactly cap empties the rest");
}

/* a round as read_round stores it: every-round values change, the rest mostly stays */
static size_t round_line(char *out, size_t cap, int r)
{
    const pf_profile_t *p = &profile_meb;
    static char fl[4000];
    size_t n = 0, f = 0;
    for (size_t q = 0; q < p->nqueries; q++) {
        if (p->queries[q].rarely && r % p->queries[q].rarely) continue;
        for (size_t k = 0; k < p->queries[q].nvals; k++, f++) {
            double v = p->queries[q].rarely ? 20.5 + (double)(q % 7) : 100.25 + r * 1.75 + (double)k;
            n = lp_field(fl, sizeof fl, n, p->queries[q].vals[k].name, v);
        }
    }
    n = lp_field(fl, sizeof fl, n, "soc_pct", 80 - r * 0.01);
    n = lp_field(fl, sizeof fl, n, "vbat_v", 14.1);
    n = lp_field(fl, sizeof fl, n, "unknown_x", 1);       /* not in the dictionary: stays text */
    int w = snprintf(out, cap, "S %d %s", 1000 + 5000 * r, fl);
    return f && w > 0 ? (size_t)w : 0;
}

static void test_pack(void)
{
    static pk_state_t wr, rd;
    static char line[5000], back[5000];
    uint8_t rec[5000];
    CHECK(pk_dict_id() != 0 && pk_dict_id() == pk_dict_id(), "dictionary id");
    pk_reset(&wr); pk_reset(&rd);
    size_t text = 0, packed = 0;
    for (int r = 0; r < 200; r++) {
        size_t n = round_line(line, sizeof line, r);
        size_t m = pk_pack(&wr, line, rec, n + 1);
        size_t b = pk_unpack(&rd, rec, m, back, sizeof back);
        CHECK(m > 0 && b == n && !strcmp(back, line), "round %d comes back unchanged (%u -> %u)", r, (unsigned)n, (unsigned)m);
        if (r) { text += n; packed += m; }
    }
    printf("packed rounds: %u -> %u bytes, %.1fx\n", (unsigned)text, (unsigned)packed, (double)text / (double)packed);
    CHECK(packed * 3 < text, "at least three times smaller");

    pk_reset(&wr); pk_reset(&rd);
    const char *t = "T 5000 duration_s=600i,distance_km=12.5,soc_start=80,soc_end=74";
    size_t m = pk_pack(&wr, t, rec, sizeof rec);
    CHECK(m && pk_unpack(&rd, rec, m, back, sizeof back) && !strcmp(back, t), "trip line: %s", back);
    CHECK(pk_pack(&wr, "S 1 x=\xc3\xa4", rec, sizeof rec) == 0, "bytes above 0x7F are refused");
    CHECK(pk_pack(&wr, "S1", rec, sizeof rec) == 0, "no header");
    uint8_t bad[] = { 'S', ' ', '1', ' ', 0x80 };          /* "unchanged" with nothing before */
    pk_reset(&rd);
    CHECK(pk_unpack(&rd, bad, sizeof bad, back, sizeof back) == 0, "unchanged without a value before is corrupt");
}

/* NOR flash in RAM: writes only clear bits; a write can be cut short to play a power loss */
static uint8_t nor[6 * FLOG_SECT];
static int cut_after = -1;
static bool nor_read(void *c, uint32_t off, void *b, size_t n) { (void)c; memcpy(b, nor + off, n); return true; }
static bool nor_write(void *c, uint32_t off, const void *b, size_t n)
{
    (void)c;
    for (size_t i = 0; i < n; i++) {
        if (cut_after == 0) return false;
        if (cut_after > 0) cut_after--;
        nor[off + i] &= ((const uint8_t *)b)[i];
    }
    return true;
}
static bool nor_erase(void *c, uint32_t off) { (void)c; memset(nor + off, 0xFF, FLOG_SECT); return true; }

typedef struct { int n, waiting; uint32_t offs[64]; char first[32]; } walk_t;
static void walk_cb(void *ctx, uint32_t off, bool waiting, const uint8_t *rec, size_t n)
{
    walk_t *w = ctx;
    if (!w->n) snprintf(w->first, sizeof w->first, "%.*s", (int)n, (const char *)rec);
    if (waiting && w->waiting < 64) w->offs[w->waiting++] = off;
    w->n++;
}

static void test_flog(void)
{
    static flog_t f;
    memset(nor, 0xFF, sizeof nor);
    f = (flog_t){ .read = nor_read, .write = nor_write, .erase = nor_erase, .nsect = 4 };
    flog_scan(&f);
    CHECK(flog_waiting(&f) == 0 && flog_next(&f, 0) < 0 && flog_room(&f, 1) == 0 && flog_fill_pct(&f) == 0, "empty");
    uint32_t dropped = 9;
    CHECK(flog_open(&f, 1, 77, &dropped) && dropped == 0 && flog_room(&f, 1) == FLOG_SECT - FLOG_HDR - 3, "open");
    CHECK(flog_room(&f, 2) == 0, "another epoch needs its own sector");
    uint8_t rec[1000];
    memset(rec, 'a', sizeof rec);
    int n = 0;
    while (flog_room(&f, 1) >= sizeof rec) { rec[0] = (uint8_t)('0' + n); CHECK(flog_append(&f, rec, sizeof rec), "append %d", n); n++; }
    CHECK(n == 4 && flog_waiting(&f) == 4 && !flog_append(&f, rec, sizeof rec), "four 1000-byte records per sector");
    CHECK(flog_open(&f, 1, 77, &dropped) && flog_append(&f, rec, 10), "second sector");
    CHECK(flog_fill_pct(&f) == 50, "two of four sectors waiting: 50 %%");

    static uint8_t sec[FLOG_SECT];
    walk_t w = {0};
    uint32_t seq; uint16_t ep; uint32_t dict;
    int s = flog_next(&f, 0);
    memcpy(sec, nor + s * FLOG_SECT, FLOG_SECT);
    CHECK(flog_walk(sec, &seq, &ep, &dict, walk_cb, &w) && seq == 1 && ep == 1 && dict == 77 && w.n == 4 && w.waiting == 4 && w.first[0] == '0', "walk the oldest");
    CHECK(flog_mark(&f, s, seq, w.offs[0]) && flog_mark(&f, s, seq, w.offs[1]) && flog_waiting(&f) == 3 && flog_fill_pct(&f) == 50, "two uploaded");
    CHECK(!flog_mark(&f, s, seq + 5, w.offs[2]), "a sector that was erased meanwhile is left alone");

    cut_after = 1;                                   /* power lost after the first byte of the length */
    CHECK(!flog_append(&f, rec, 50) && f.cur < 0, "half record closes the sector");
    cut_after = -1;
    flog_scan(&f);                                   /* restart */
    CHECK(flog_waiting(&f) == 3 && f.cur < 0, "after a restart: what waits is still known (%u)", (unsigned)flog_waiting(&f));
    CHECK(flog_open(&f, 2, 77, &dropped) && dropped == 0 && f.cur == 2, "a start opens a fresh sector");
    cut_after = 2 + 20;                              /* length and line written, state byte not */
    CHECK(!flog_append(&f, rec, 20), "cut before the state byte");
    cut_after = -1;
    flog_scan(&f);
    CHECK(flog_waiting(&f) == 3, "the uncommitted record is not counted");
    memcpy(sec, nor + 2 * FLOG_SECT, FLOG_SECT);
    w = (walk_t){0};
    CHECK(flog_walk(sec, &seq, &ep, &dict, walk_cb, &w) && w.n == 0 && seq == 3 && ep == 2, "and not walked");

    CHECK(flog_open(&f, 2, 77, &dropped) && dropped == 0 && f.cur == 3, "fourth sector");
    CHECK(flog_open(&f, 2, 77, &dropped) && dropped == 2 && f.cur == 0 && flog_waiting(&f) == 1, "full: the oldest goes with its two waiting records");
    CHECK(flog_next(&f, 0) == 1 && flog_next(&f, 2) < 0, "oldest waiting is the second sector");
}

/* the ring over two regions: sectors 0..2 "buf", 3..5 the free firmware slot */
static void test_flog_ext(void)
{
    static flog_t f;
    uint32_t dropped;
    uint8_t rec[10] = "0123456789";
    memset(nor, 0xFF, sizeof nor);
    f = (flog_t){ .read = nor_read, .write = nor_write, .erase = nor_erase, .nsect = 6 };
    flog_scan(&f);
    for (int i = 0; i < 9; i++) CHECK(flog_open(&f, 1, 77, &dropped) && flog_append(&f, rec, sizeof rec), "fill %d", i);
    /* now: sectors 0..2 hold seq 7..9, sectors 3..5 seq 4..6 */
    f.ext_first = 3; f.ext_min_seq = 10;
    flog_scan(&f);
    CHECK(flog_waiting(&f) == 3, "left-overs in the slot do not wait (%u)", (unsigned)flog_waiting(&f));
    CHECK(flog_next(&f, 0) == 0 && flog_next(&f, 7) == 1 && flog_next(&f, 8) == 2 && flog_next(&f, 9) < 0, "nor are they next");
    CHECK(flog_open(&f, 1, 77, &dropped) && f.cur == 3 && dropped == 0 && f.seq[3] == 10 && flog_append(&f, rec, sizeof rec), "a left-over sector is reused");
    flog_scan(&f);
    CHECK(flog_waiting(&f) == 4 && f.seq[3] == 10 && !f.seq[4] && !f.seq[5], "a sector from min_seq on is kept");
    for (int i = 4; i <= 5; i++) CHECK(flog_open(&f, 1, 77, &dropped) && f.cur == i && dropped == 0 && flog_append(&f, rec, sizeof rec), "slot sector %d", i);
    CHECK(flog_open(&f, 1, 77, &dropped) && f.cur == 0 && dropped == 1 && flog_append(&f, rec, sizeof rec), "from the slot back to buf");
    flog_scan(&f);
    static const int order[] = { 1, 2, 3, 4, 5, 0 };
    uint32_t after = 0;
    for (int i = 0; i < 6; i++) {
        int s = flog_next(&f, after);
        CHECK(s == order[i], "upload order %d: sector %d", i, s);
        if (s < 0) break;
        after = f.seq[s];
    }
    CHECK(flog_next(&f, after) < 0 && flog_waiting(&f) == 6, "six waiting over both regions");

    /* "buf" full and wrapped (newest in sector 0) when the slot comes: the slot fills before anything waiting goes */
    memset(nor, 0xFF, sizeof nor);
    f = (flog_t){ .read = nor_read, .write = nor_write, .erase = nor_erase, .nsect = 3 };
    flog_scan(&f);
    for (int i = 0; i < 4; i++) CHECK(flog_open(&f, 1, 77, &dropped) && flog_append(&f, rec, sizeof rec), "wrap %d", i);
    CHECK(f.cur == 0 && flog_waiting(&f) == 3, "buf wrapped, three waiting");
    f.nsect = 6; f.ext_first = 3; f.ext_min_seq = 5;
    flog_scan(&f);
    for (int i = 3; i <= 5; i++) CHECK(flog_open(&f, 1, 77, &dropped) && f.cur == i && dropped == 0 && flog_append(&f, rec, sizeof rec), "empty slot sector %d first", i);
    CHECK(flog_open(&f, 1, 77, &dropped) && f.cur == 1 && dropped == 1, "then the oldest (seq 2 in sector 1)");
    memcpy(nor + 2 * FLOG_SECT, "BLOG\x63\0\0\0\x01\0\0\0", 12);  /* spare 0: not a ring header */
    flog_scan(&f);
    CHECK(f.seq[2] == 0, "a header without spare 0xFFFF is not taken");
}

int main(void)
{
    test_ring(); test_pack(); test_flog(); test_flog_ext();
    test_fixture(); test_gps(); test_isotp(); test_time(); test_text();
    test_up(); test_cfg(); test_sessions(); test_climb_and_recup(); test_use();
    test_cfg_blanks(); test_syncs(); test_dtc(); test_status(); test_kept(); test_kept_utc(); test_round(); test_round_read(); test_jolt();
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
