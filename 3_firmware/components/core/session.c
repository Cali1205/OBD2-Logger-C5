#include "core.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ================================================================ may the car be asked? */
#define GEAR_P 8              /* gear_raw: 8 P, 7 R or N, 5 D, 12 B */
#define AUX_OFF_KW 0.4        /* in P with the car on the high-voltage consumers take 1 kW and more, switched off 0.1 to 0.3 */
#define AUX_NONE_KW 25        /* 25.4 (raw FE, no value) is said once, in the moment of switching off */
#define LOST_MS 30000         /* without an answer, driving or in gear */

void use_init(use_t *u, int64_t now, int wait_s, int quiet_s)
{
    *u = (use_t){ .wait_ms = wait_s * 1000, .quiet_ms = quiet_s * 1000, .since = now };
}

use_act_t use_feed(use_t *u, const sample_t *x)
{
    if (x->has_speed) u->moving = x->speed >= 1;
    else if (x->has_gear && x->gear == GEAR_P) u->moving = false;
    /* The gear comes only every other round: with the consumers gone, the last one is out of date. The unit that knows
     * both was silent for minutes on some days, while others answered: standing, that counts as off. */
    bool gone = x->has_aux ? x->aux_kw < AUX_OFF_KW || x->aux_kw > AUX_NONE_KW : x->has_soc;
    if (x->has_gear) u->in_gear = x->gear != GEAR_P;
    else if (gone) u->in_gear = false;
    /* The consumers go within a round when the car is switched off, the speed only three minutes later: long after
     * the locking. */
    bool other = x->has_mode && x->mode != 1;        /* charging or off */
    if (x->has_soc && (x->has_speed || (x->has_gear && u->in_gear)) && !other && (u->moving || u->in_gear || !gone)) {
        if (u->moving || u->in_gear || !u->seen) u->since = x->dev_ms;
        u->seen = true; u->off = 0;
        return x->dev_ms - u->since > u->quiet_ms ? USE_STOP : USE_ASK;
    }
    /* not on yet, or the answers stopped while driving or at a traffic light (bus trouble): that is no switching off */
    int patience = other && (u->seen || x->mode > 1) ? 0 : !u->seen ? u->wait_ms : u->moving || u->in_gear ? LOST_MS : 0;
    if (patience) return x->dev_ms - u->since > patience ? USE_STOP : USE_WAIT;
    return u->off++ ? USE_STOP : USE_AGAIN;
}

/* ================================================================ trips and charges */
#define CHARGE_A 1.0          /* current into the battery at standstill that counts as charging */
#define CHARGE_END_MS 120000  /* no charging current for this long ends a charge */
#define ALT_STEP_M 3          /* the car's height comes in steps of 2 m and flickers by one: less than this is no climb */
#define BRAKE_NM (-20)        /* rear motor torque that counts as recuperating */
#define BRAKE_MIN 20          /* rounds of it an efficiency needs */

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
    if (is_active && x->has_alt) {                                /* standing, the car's position drifts */
        if (!a->has_alt) a->alt = x->alt;
        a->has_alt = true;
        double d = x->alt - a->alt;
        if (fabs(d) >= ALT_STEP_M) { if (d > 0) a->up_m += d; else a->down_m -= d; a->alt = x->alt; }
    }
    /* Recuperation: what reaches the battery and the consumers, of what the motor takes from the wheels. The
     * motor's speed comes only every few rounds, but it is the road speed times the gear ratio. */
    if (!x->has_speed || x->speed < 10) return;
    if (x->has_rpm) { a->rpm_sum += fabs(x->rpm); a->rpm_kmh += x->speed; }
    if (x->has_torque && x->torque_nm < BRAKE_NM && x->has_current && x->has_voltage && x->has_aux) {
        a->brake_kw += x->current_a * x->voltage_v / 1000.0 + x->aux_kw;
        a->brake_nmkmh -= x->torque_nm * x->speed;
        a->brake_n++;
    }
}

/* in percent, -1: unknown. Above 100 there is a second motor whose torque is not read. */
static double recup_eff(const sess_acc_t *a)
{
    if (a->brake_n < BRAKE_MIN || a->rpm_kmh <= 0 || a->rpm_sum <= 0) return -1;
    double e = 100.0 * a->brake_kw / (a->brake_nmkmh * a->rpm_sum / a->rpm_kmh * 2 * M_PI / 60000.0);
    return e > 0 && e <= 100 ? e : -1;
}

static size_t acc_line(const sess_acc_t *a, char kind, char *out, size_t cap)
{
    char f[560]; size_t n = 0;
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
        if (a->has_alt) { n = lp_field(f, sizeof f, n, "climb_m", a->up_m); n = lp_field(f, sizeof f, n, "descent_m", a->down_m); }
        double eff = recup_eff(a);
        if (eff > 0) n = lp_field_prec(f, sizeof f, n, "recup_eff_pct", eff, 1);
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
    /* damaged on the card: one byte that is no UTF-8 and the server refuses the whole batch, every time */
    for (size_t i = 0; i < fl; i++) if ((unsigned char)fields[i] < 0x20 || (unsigned char)fields[i] > 0x7E) return 0;
    int64_t utc;
    if (!timefix_map(pts, npts, dev, &utc)) return 0;
    int w = snprintf(out, cap, "%s,vehicle=%s %.*s %lld\n", table, vtag, (int)fl, fields, (long long)utc);
    return (w < 0 || (size_t)w >= cap) ? 0 : (size_t)w;
}
