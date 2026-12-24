/* One round of requests to the car, decoded into one stored line; and the car's clock. */
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "logger.h"

static const char *TAG = "main";
static char line[4600];
static char miss[700];          /* why values are missing: for the app, not the card */

typedef struct {
    size_t n, mn;               /* used of line[] and miss[] */
    int answered;
    double soc_raw;
    bool awake;                 /* a sleeping car answers nothing: failures count only once the required query has answered */
    uint32_t early;             /* bit qi: failed before that */
} round_t;

static void count_miss(const pf_query_t *q, uint8_t *fail, bool *dropped)
{
    if (!*dropped && ++*fail >= 3) { *dropped = true; ESP_LOGW(TAG, "%s: no answer three times - asked only once a minute now", q->vals[0].name); }
}

/* One query's result into the round. False: the required one did not answer, the round is over. */
static bool take_result(round_t *rd, size_t qi, int r, const uint8_t *pl, size_t pn, uint8_t *fail, bool *dropped, sample_t *x)
{
    const pf_query_t *q = &profile_meb.queries[qi];
    if (r != Q_OK) {
        if (r == Q_NEGATIVE) rd->answered++;     /* the unit is there, it just does not know this identifier */
        /* Without an answer for the charge level the car is asleep or the bus is not there: do not
         * fire the other eighty at it. Only the GPS goes before it. */
        if (q->required) return false;
        if (rd->awake) count_miss(q, &fail[qi], &dropped[qi]);
        else if (qi < 32) rd->early |= 1u << qi;
        if (rd->mn < sizeof miss - 64)
            rd->mn += snprintf(miss + rd->mn, sizeof miss - rd->mn, "%s%s=%s%s", rd->mn ? "," : "", q->vals[0].name,
                               r == Q_NEGATIVE ? "refused" : r == Q_TX_FAILED ? "txfail" : "none", dropped[qi] ? "-dropped" : "");
        return true;
    }
    rd->answered++; fail[qi] = 0; dropped[qi] = false;
    if (q->required) {
        rd->awake = true;
        for (size_t i = 0; i < qi && i < 32; i++) if (rd->early >> i & 1) count_miss(&profile_meb.queries[i], &fail[i], &dropped[i]);
    }
    for (uint8_t k = 0; k < q->nvals; k++) {
        double v;
        if (!pf_decode(&q->vals[k], pl, pn, &v)) continue;
        const char *nm = q->vals[k].name;
        rd->n = lp_field_prec(line, sizeof line, rd->n, nm, v, q->vals[k].put > 3 ? q->vals[k].put : 3);
        round_value(x, &rd->soc_raw, nm, v);
    }
    return true;
}

/* the derived values, then the line to the card and the app */
static void finish_line(const cfg_t *c, const round_t *rd, sample_t *x)
{
    if (rd->mn) ble_say("miss %lld %s", (long long)x->dev_ms, miss);
    if (rd->soc_raw < 0) return;
    size_t n = round_derived(line, sizeof line, rd->n, x, rd->soc_raw);
    n = lp_field(line, sizeof line, n, "vbat_v", vbat_read());
    if (v2x_on(c)) n = v2x_round_fields(line, sizeof line, n);

    static char stored[sizeof line + 32];
    snprintf(stored, sizeof stored, "S %lld %s", (long long)x->dev_ms, line);
    if (!storage_append(stored) && storage_has_card()) ESP_LOGE(TAG, "card write failed");
    ble_send_round(stored);
}

/* One round: every query that is due, answers decoded into one stored line. Returns how many
 * control units answered; fills x for the trip/charge bookkeeping. */
int read_round(const cfg_t *c, uint32_t round, uint8_t *fail, bool *dropped, sample_t *x)
{
    const pf_profile_t *p = &profile_meb;
    round_t rd = { .soc_raw = -1 };
    memset(x, 0, sizeof *x);
    line[0] = 0;
    x->dev_ms = dev_ms();
    for (size_t qi = 0; qi < p->nqueries; qi++) {
        const pf_query_t *q = &p->queries[qi];
        /* a dropped unit is asked again every 12th round: some only wake a while after the car starts */
        if ((dropped[qi] && round % 12 != 0) || (q->rarely && round % q->rarely != 0)) continue;
        const uint8_t *pl; size_t pn;
        int r = can_query(&p->addrs[q->addr], q->req, (uint8_t)c->can_pad, &pl, &pn);
        if (!take_result(&rd, qi, r, pl, pn, fail, dropped, x)) return rd.answered;
    }
    finish_line(c, &rd, x);
    return rd.answered;
}

/* The car's own clock (OCU, 22 22 B3, UTC) as a time reference: drives without WLAN or app can be
 * dated too. Like the server's Date header, one reference per ten minutes. */
void car_clock(const cfg_t *c, uint32_t epoch)
{
    static const pf_addr_t ocu = { "OCU", 0x17FC00BAu, 0x17FE00BAu, true };
    static const uint8_t req[3] = { 0x22, 0x22, 0xB3 };
    static int64_t next_due;
    const uint8_t *pl; size_t pn;
    int64_t t = dev_ms();
    if (t < next_due) return;
    next_due = t + TIME_REF_EVERY_MS;                     /* also after a failure: no timeout in every round */
    if (can_query(&ocu, req, (uint8_t)c->can_pad, &pl, &pn) != Q_OK) return;
    int64_t utc = meb_car_utc_ms(pl, pn);
    /* the OCU answers but has no time yet (just woke): ask again in 30 s, a short trip needs it early */
    if (utc < 0) { ESP_LOGW(TAG, "car clock not set yet"); next_due = t + 30000; return; }
    storage_add_sync(epoch, (t + dev_ms()) / 2, utc);    /* the answer took a while (response pending) */
}

/* Read only: 19 02 asks, nothing is ever cleared. A unit with more than 127 codes does not fit ISOTP_MAX
 * and reports "none". */
void read_faults(const cfg_t *c)
{
    static const uint8_t req[3] = { 0x19, 0x02, 0x0D };     /* reportDTCByStatusMask: active, pending, confirmed */
    unsigned codes = 0, answered = 0;
    for (size_t i = 0; i < profile_meb.naddrs; i++) {
        const pf_addr_t *a = &profile_meb.addrs[i];
        const uint8_t *pl; size_t pn;
        int r = can_query(a, req, (uint8_t)c->can_pad, &pl, &pn);
        if (r == Q_NEGATIVE) { ble_say("dtc %s refused", a->name); answered++; }
        else if (r != Q_OK) ble_say("dtc %s none", a->name);
        else {
            answered++;
            ble_say("dtc %s %u", a->name, (unsigned)(pn / 4));
            uint32_t code; uint8_t status;
            for (size_t k = 0; uds_dtc(pl, pn, k, &code, &status); k++, codes++)
                ble_say("dtc-code %s %06X %02X", a->name, (unsigned)code, status);
        }
    }
    ble_say("dtc-end %u %u", codes, answered);
}
