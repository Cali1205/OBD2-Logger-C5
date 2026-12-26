/* Car2X decoding and own-car tracking (components/core/v2x.c).
 *   gcc -std=c11 -Wall -Wextra -Icomponents/core/include test/host/test_v2x.c components/core/[a-z]*.c -lm
 *   ./a.out                 frames in v2x_frames.h (real ones, positions moved)
 *   ./a.out capture.pcap    also a whole drive: statistics and plausibility. Linktype 105 (v2x2map) or
 *                           127 (radiotap, the logger's own capture from tools/v2x_dump.py) */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "core.h"
#include "v2x.h"
#include "v2x_frames.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define NEAR(a, b, eps) (fabs((a) - (b)) <= (eps))

static void test_frames(void)
{
    v2x_msg_t m;
    for (int i = 0; i < NFRAMES; i++) {
        const frame_t *f = &FRAMES[i];
        bool ok = v2x_decode(f->b, f->n, &m);
        CHECK(ok, "frame %d not decoded", i);
        if (!ok) continue;
        CHECK(m.secured == f->secured && m.port == f->port, "frame %d: secured %d port %u", i, m.secured, m.port);
        CHECK(NEAR(m.lat, f->lat, 1e-7) && NEAR(m.lon, f->lon, 1e-7), "frame %d: %.7f %.7f", i, m.lat, m.lon);
        CHECK(NEAR(m.speed_kmh, f->kmh, 0.01) && (isnan(f->heading) ? isnan(m.heading_deg) : NEAR(m.heading_deg, f->heading, 0.01)),
              "frame %d: %.2f km/h %.1f°", i, m.speed_kmh, m.heading_deg);
        CHECK(m.tst == f->tst, "frame %d: tst %u", i, (unsigned)m.tst);
        CHECK(m.cam == f->cam, "frame %d: cam %d", i, m.cam);
        if (!f->cam) continue;
        CHECK(m.station_type == f->station_type && m.drive_dir == f->drive_dir, "frame %d: type %d dir %d", i, m.station_type, m.drive_dir);
        CHECK((isnan(f->acc_long) ? isnan(m.acc_long) : NEAR(m.acc_long, f->acc_long, 1e-9)) &&
              (isnan(f->yaw) ? isnan(m.yaw_dps) : NEAR(m.yaw_dps, f->yaw, 1e-9)) &&
              (isnan(f->curv) ? isnan(m.curvature) : NEAR(m.curvature, f->curv, 1e-9)),
              "frame %d: acc %.1f yaw %.2f curv %.4f", i, m.acc_long, m.yaw_dps, m.curvature);
        CHECK(m.lights == f->lights && m.accel_ctl == f->ctl, "frame %d: lights %d ctl %d", i, m.lights, m.accel_ctl);
    }
    /* not ITS-G5: a beacon, and a frame cut in the middle of the GN header */
    static const uint8_t beacon[40] = { 0x80, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    CHECK(!v2x_decode(beacon, sizeof beacon, &m), "beacon decoded");
    CHECK(!v2x_decode(FRAMES[0].b, 40, &m), "cut frame decoded");
    /* a CAM cut inside the high-frequency container (the signature comes after it): position yes, CAM values no */
    for (int i = 0; i < NFRAMES; i++) if (FRAMES[i].cam) {
        CHECK(v2x_decode(FRAMES[i].b, FRAMES[i].cam_cut, &m) && m.has_pos && !m.cam, "short CAM %d", i);
        break;
    }
}

/* two cars side by side, then the own one changes its address */
static void test_ego(void)
{
    v2x_ego_t e = { 0 };
    v2x_msg_t own = { .has_pos = true, .mac = { 1 }, .lat = 50, .lon = 8, .speed_kmh = 50 }, other = own;
    other.mac[0] = 2; other.lon += 0.0002;                  /* 14 m to the side, same speed */
    CHECK(!v2x_ego_feed(&e, &own, 0, NAN, NAN, NAN), "no lock without the car's position");
    CHECK(v2x_ego_feed(&e, &own, 100, 50.0001, 8, 48), "lock at the car's position");
    int64_t t = 100;
    for (int i = 0; i < 20; i++) {
        t += 700; own.lat += 0.0001; other.lat += 0.0001;
        CHECK(v2x_ego_feed(&e, &own, t, NAN, NAN, NAN), "own %d", i);
        CHECK(!v2x_ego_feed(&e, &other, t + 30, NAN, NAN, NAN), "the car alongside %d", i);
    }
    own.mac[0] = 3; int took = 0;                           /* pseudonym change: same place, new address */
    for (int i = 0; i < 6; i++) {
        t += 700; own.lat += 0.0001; other.lat += 0.0001;
        took += v2x_ego_feed(&e, &own, t, NAN, NAN, NAN);
        CHECK(!v2x_ego_feed(&e, &other, t + 30, NAN, NAN, NAN), "the car alongside after the change %d", i);
    }
    CHECK(e.changes == 1 && took >= 2 && e.mac[0] == 3, "change taken: changes %u took %d", (unsigned)e.changes, took);
    CHECK(!v2x_ego_feed(&e, &own, t + 20000, NAN, NAN, NAN) && !e.locked, "lost after silence");
}

/* parked at a road: cars pass, a loud one stands beside it; then the own car is driven off */
static void test_park(void)
{
    v2x_park_t p = { 0 };
    v2x_msg_t m = { .has_pos = true, .mac = { 7 }, .lat = 50, .lon = 8, .speed_kmh = 0 };
    bool any = false;
    for (int i = 0; i < 100; i++) any |= v2x_drove_off(&p, &m, -50);
    m.lat = 50.01;
    for (int i = 0; i < 100; i++) any |= v2x_drove_off(&p, &m, -50);
    m.speed_kmh = 15;
    for (int i = 0; i < 20; i++) { m.lat = 50.013 + i * 4 / 111195.0; any |= v2x_drove_off(&p, &m, -60); }
    CHECK(!any, "a car switched on beside the parked one and driven off, its position jumps");
    m.speed_kmh = 50;
    for (int car = 8; car < 20; car++) for (int i = -80; i <= 80; i++) {    /* 6 m per message, at 5 m; the level as in free space */
        m.mac[0] = (uint8_t)car; m.lat = 50 + (car % 2 ? i : -i) * 6 / 111195.0;
        any |= v2x_drove_off(&p, &m, (int)(-50 - 20 * log10(hypot(i * 6, 5) / 5)));
    }
    CHECK(!any, "cars passing");
    int at = -1;                                             /* and with others coming towards it */
    for (int i = 0; i < 80 && at < 0; i++) {
        m.lat = 50 + i * 6 / 111195.0;
        m.mac[0] = (uint8_t)(20 + i / 2); any |= v2x_drove_off(&p, &m, -60);
        m.mac[0] = 9; if (v2x_drove_off(&p, &m, -57)) at = i * 6;
    }
    CHECK(at > 250 && at < 290 && !any, "own car driven off: noticed after %d m", at);
}

static void test_line(void)
{
    v2x_msg_t m;
    for (int i = 0; i < NFRAMES; i++) {
        if (!FRAMES[i].cam || !v2x_decode(FRAMES[i].b, FRAMES[i].n, &m)) continue;
        char l[400], lp[600];
        size_t n = v2x_line(&m, 12345, l, sizeof l);
        sync_pt_t pt = { 12000, 1795797527000LL };
        CHECK(n && !strncmp(l, "V 12345 lat=", 12), "line %s", l);
        CHECK(line_to_lp(l, "idbuzz", &pt, 1, lp, sizeof lp) && !strncmp(lp, "cam,vehicle=idbuzz lat=", 23) &&
              strstr(lp, " 1795797527345\n"), "lp %s", lp);
        CHECK(!v2x_line(&m, 1, l, 30), "too small");
        break;
    }
}

/* ---------------------------------------------------------------- a whole drive (not in the repository) */
static double metres(double dlat, double dlon, double lat) { return hypot(dlat, dlon * cos(lat * M_PI / 180)) * 111195; }
static void test_capture(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) { printf("cannot open %s\n", path); fails++; return; }
    static uint8_t b[4 << 20];
    size_t len = fread(b, 1, sizeof b, fp); fclose(fp);
    if (len < 24 || *(uint32_t *)b != 0xa1b2c3d4u) { printf("not a pcap\n"); fails++; return; }
    bool radiotap = *(uint32_t *)(b + 20) == 127;
    int rssi_n = 0; double rssi_sum = 0;
    v2x_ego_t e = { 0 };
    int frames = 0, its = 0, cams = 0, ego = 0, hf = 0, lights = 0;
    double max_kmh = 0, max_dt = 0, err_yaw = 0, err_yaw_flip = 0, err_acc = 0; int n_yaw = 0, n_acc = 0;
    double t0 = -1, toff = 0, tmax = 0, last_t = -1, prev_head = NAN, prev_kmh = NAN, prev_t = 0;
    v2x_park_t park = { 0 }; int starts = 0, late = 0; bool off = false; double lat0 = 0, lon0 = 0, other_m = 0;
    for (size_t o = 24; o + 16 <= len;) {
        uint32_t s = *(uint32_t *)(b + o), us = *(uint32_t *)(b + o + 4), il = *(uint32_t *)(b + o + 8);
        const uint8_t *p = b + o + 16; o += 16 + il;
        int rssi = 0;
        if (radiotap) {
            uint16_t rl = (uint16_t)(p[2] | p[3] << 8);
            if (rl == 9 && p[4] == 0x20) { rssi = (int8_t)p[8]; rssi_sum += rssi; rssi_n++; }   /* the logger's: dBm signal only */
            p += rl; il -= rl;
        }
        double t = s + us / 1e6 + toff;
        /* the logger stamps with its device clock, which restarts at every power-on: keep time going forward */
        if (t0 >= 0 && t < tmax) { toff += tmax - t + 60; t = tmax + 60; }
        if (t > tmax) tmax = t;
        if (t0 < 0) t0 = t;
        frames++;
        v2x_msg_t m;
        if (!v2x_decode(p, il, &m)) continue;
        its++; cams += m.cam;
        /* no OBD in a capture: while nothing is locked, a sender stands in for the car's position - the first
         * one heard, or with the logger's RSSI the first one closer than -70 dBm (the own car is at -50..-65,
         * others mostly below -80; a capture spans several power-ons, each starting wherever the car was) */
        bool near = !e.locked && (!rssi || rssi > -70);
        bool own = v2x_ego_feed(&e, &m, (int64_t)((t - t0) * 1000), near ? m.lat : NAN, near ? m.lon : NAN, NAN);
        /* heard again after a minute: as if it had been parked there. That drive must be noticed within 450 m */
        if (rssi && own && (last_t < 0 || t - last_t > 60)) { starts++; off = true; park = (v2x_park_t){ 0 }; lat0 = m.lat; lon0 = m.lon; }
        if (rssi && off && v2x_drove_off(&park, &m, rssi)) off = false;
        if (own && off && metres(m.lat - lat0, m.lon - lon0, m.lat) > 450) { late++; off = false; }
        if (!own) {
            /* how far away is another car heard as loud as the own one? */
            if (rssi >= -68 && rssi && t * 1000 - (e.t_ms + t0 * 1000) < 1000) other_m = fmax(other_m, metres(m.lat - e.lat, m.lon - e.lon, m.lat));
            continue;
        }
        ego++;
        if (last_t >= 0 && t - last_t > max_dt && t - last_t < 60) max_dt = t - last_t;
        last_t = t;
        if (m.speed_kmh > max_kmh) max_kmh = m.speed_kmh;
        if (!m.cam) continue;
        hf += !isnan(m.yaw_dps); lights += m.lights >= 0;
        /* yaw rate against the turn of the heading, braking/accelerating against the change of speed */
        double dt = t - prev_t;
        if (dt > 0.2 && dt < 1.5 && !isnan(prev_head) && !isnan(m.heading_deg) && m.speed_kmh > 15 && !isnan(m.yaw_dps)) {
            double dh = fmod(m.heading_deg - prev_head + 540, 360) - 180;
            err_yaw += fabs(-dh / dt - m.yaw_dps); err_yaw_flip += fabs(dh / dt - m.yaw_dps); n_yaw++;   /* heading clockwise, yaw counter-clockwise */
        }
        if (dt > 0.2 && dt < 1.5 && !isnan(prev_kmh) && !isnan(m.acc_long)) { err_acc += fabs((m.speed_kmh - prev_kmh) / 3.6 / dt - m.acc_long); n_acc++; }
        prev_head = m.heading_deg; prev_kmh = m.speed_kmh; prev_t = t;
    }
    printf("capture: %d frames, %d ITS-G5, %d CAM; own car %d frames, %u locks, %u pseudonym changes, %.0f km/h max, longest gap %.1f s\n",
           frames, its, cams, ego, (unsigned)e.locks, (unsigned)e.changes, max_kmh, max_dt);
    printf("  own CAMs with HF values %d, with lights %d; |yaw - heading turn| %.2f °/s, |acc - speed change| %.2f m/s² (means)\n",
           hf, lights, n_yaw ? err_yaw / n_yaw : NAN, n_acc ? err_acc / n_acc : NAN);
    printf("  (yaw with the opposite sign: %.2f °/s)\n", n_yaw ? err_yaw_flip / n_yaw : NAN);
    if (rssi_n) printf("  RSSI mean %.1f dBm over %d frames\n", rssi_sum / rssi_n, rssi_n);
    CHECK(!late, "%d of %d starts not noticed", late, starts);
    CHECK(other_m < 125, "another car as loud as the own one, %.0f m away", other_m);
    if (starts) printf("  %d starts; other cars as loud as the own one up to %.0f m away\n", starts, other_m);
    CHECK(its == frames, "every frame decodes");
    CHECK(ego > its * 9 / 10, "own car %d of %d", ego, its);
    /* town driving makes the heading noisy: the sign must fit better than the opposite one */
    CHECK(n_yaw > 100 && err_yaw / n_yaw < 5 && err_yaw < err_yaw_flip, "yaw rate plausible");
    CHECK(n_acc > 100 && err_acc / n_acc < 1, "acceleration plausible");
}

int main(int argc, char **argv)
{
    test_frames(); test_ego(); test_park(); test_line();
    if (argc > 1) test_capture(argv[1]);
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
