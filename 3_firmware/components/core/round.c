/* A read round: what is asked together, the answers as one line, which values feed trips and charges, and the
 * fields derived from them. */
#include "core.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define F(m) offsetof(sample_t, m)
static const struct { const char *name; uint16_t val, has; } feeds[] = {    /* has 0: no flag of its own */
    { "speed_kmh", F(speed), F(has_speed) },           { "current_a", F(current_a), F(has_current) },
    { "voltage_v", F(voltage_v), F(has_voltage) },     { "odometer_km", F(odo), F(has_odo) },
    { "discharge_kwh", F(dis_kwh), F(has_dis) },       { "charged_kwh", F(chg_kwh), F(has_chg) },
    { "outside_temp_c", F(outside_c), F(has_temp) },   { "gps_lat", F(lat), 0 },
    { "gps_lon", F(lon), F(has_gps) },                 /* pf_decode gives lat and lon both or neither */
    { "gps_alt", F(alt), F(has_alt) },                 { "mode", F(mode), F(has_mode) },
    { "gear_raw", F(gear), F(has_gear) },              { "aux_load_kw", F(aux_kw), F(has_aux) },
    { "torque_rear_nm", F(torque_nm), F(has_torque) }, { "motor_rpm", F(rpm), F(has_rpm) },
};
#undef F

void round_value(sample_t *x, double *soc_raw, const char *name, double v)
{
    if (!strcmp(name, "soc_raw")) { *soc_raw = v; return; }
    for (size_t i = 0; i < sizeof feeds / sizeof feeds[0]; i++) {
        if (strcmp(name, feeds[i].name)) continue;
        *(double *)((char *)x + feeds[i].val) = v;
        if (feeds[i].has) *(bool *)((char *)x + feeds[i].has) = true;
        return;
    }
}

size_t round_derived(char *line, size_t cap, size_t len, sample_t *x, double soc_raw)
{
    double bms = meb_soc_bms(soc_raw);
    x->soc = meb_soc_hmi(bms); x->has_soc = true;
    len = lp_field(line, cap, len, "soc_bms_pct", bms);
    len = lp_field(line, cap, len, "soc_pct", x->soc);
    if (x->has_current && x->has_voltage) len = lp_field(line, cap, len, "power_kw", x->current_a * x->voltage_v / 1000.0);
    return len;
}

#define TOGETHER 3                   /* identifiers in one request: more do not fit into a single frame */
#define AGAIN 12                     /* rounds, about a minute: then what was given up is tried again */

typedef struct { size_t n, len[TOGETHER]; uint8_t q[TOGETHER]; const uint8_t *at[TOGETHER]; } group_t;   /* queries and their data */

/* a query without an answer three times is asked only once a minute: some units wake a while after the car starts */
static bool due(const round_t *r, size_t i, uint32_t round)
{
    unsigned rarely = profile_meb.queries[i].rarely;
    return !(r->q[i].dropped && round % AGAIN) && !(rarely && round % rarely);
}

static void missed(round_t *r, size_t i) { if (!r->q[i].dropped) r->q[i].dropped = ++r->q[i].fail >= 3; }

/* One request for query g->q[0] and up to two more that are due, of the same unit and of known length. The answer
 * is "data id data id data" behind the first echo, in the order asked, each as long as when it is asked alone.
 * False if there is nothing to ask together or the answer is not exactly that: then the unit is asked one by one. */
static bool ask_together(round_t *r, uint32_t round, ask_fn ask, group_t *g)
{
    const pf_query_t *q = profile_meb.queries, *q0 = &q[g->q[0]];
    if (!r->q[g->q[0]].len || round < r->alone_until[q0->addr]) return false;
    uint8_t req[1 + 2 * TOGETHER];
    memcpy(req, q0->req, 3);
    for (size_t j = g->q[0] + 1u; j < profile_meb.nqueries && g->n < TOGETHER; j++) {
        if (q[j].addr != q0->addr || q[j].required || !r->q[j].len || !due(r, j, round)) continue;
        memcpy(req + 1 + 2 * g->n, q[j].req + 1, 2);
        g->q[g->n++] = (uint8_t)j;
    }
    if (g->n == 1) return false;
    const uint8_t *pl = NULL;
    size_t pn = 0, o = 0;
    bool ok = ask(&profile_meb.addrs[q0->addr], req, (uint8_t)(1 + 2 * g->n), &pl, &pn) == Q_OK;
    for (size_t i = 0; ok && i < g->n; i++) {
        size_t id = i ? 2 : 0, len = r->q[g->q[i]].len;
        ok = o + id + len <= pn && !memcmp(pl + o, q[g->q[i]].req + 1, id);
        g->at[i] = pl + o + id; g->len[i] = len;
        o += id + len;
    }
    if (ok && o == pn) return true;
    r->alone_until[q0->addr] = round + AGAIN;
    return false;
}

int round_read(round_t *r, uint32_t round, ask_fn ask, char *line, size_t cap, char *miss, size_t mcap, sample_t *x)
{
    const pf_profile_t *p = &profile_meb;
    bool done[PF_QUERIES] = { false }, awake = false;     /* awake: the required query answered; a sleeping car's failures do not count */
    size_t n = 0, mn = 0;
    int answered = 0;
    double soc_raw = -1;
    line[0] = miss[0] = 0;
    for (size_t qi = 0; qi < p->nqueries; qi++) {
        if (done[qi] || !due(r, qi, round)) continue;
        const pf_query_t *q = &p->queries[qi];
        group_t g = { .n = 1, .q = { (uint8_t)qi } };
        if (!ask_together(r, round, ask, &g)) {
            int res = ask(&p->addrs[q->addr], q->req, 3, &g.at[0], &g.len[0]);
            g.n = 1;
            r->q[qi].len = res == Q_OK && g.len[0] <= UINT8_MAX ? (uint8_t)g.len[0] : 0;
            if (res == Q_NEGATIVE) answered++;               /* the unit is there, it just does not know this identifier */
            if (res != Q_OK) {
                /* no charge level: the car is asleep or the bus is not there, do not fire the other eighty at it */
                if (q->required) { miss[0] = 0; return answered; }
                if (awake) missed(r, qi);
                if (mn + 64 < mcap)
                    mn += (size_t)snprintf(miss + mn, mcap - mn, "%s%s=%s%s", mn ? "," : "", q->vals[0].name,
                                           res == Q_NEGATIVE ? "refused" : res == Q_TX_FAILED ? "txfail" : "none", r->q[qi].dropped ? "-dropped" : "");
                continue;
            }
        }
        if (q->required) {
            awake = true;
            for (size_t i = 0; i < qi; i++) if (!done[i] && due(r, i, round)) missed(r, i);
        }
        for (size_t i = 0; i < g.n; i++) {
            const pf_query_t *gq = &p->queries[g.q[i]];
            answered++; done[g.q[i]] = true; r->q[g.q[i]].fail = 0; r->q[g.q[i]].dropped = false;
            for (uint8_t v = 0; v < gq->nvals; v++) {
                const pf_val_t *val = &gq->vals[v];
                double d;
                if (!pf_decode(val, g.at[i], g.len[i], &d)) continue;
                n = lp_field_prec(line, cap, n, val->name, d, val->put > 3 ? val->put : 3);
                round_value(x, &soc_raw, val->name, d);
            }
        }
    }
    if (soc_raw >= 0) round_derived(line, cap, n, x, soc_raw);
    return answered;
}
