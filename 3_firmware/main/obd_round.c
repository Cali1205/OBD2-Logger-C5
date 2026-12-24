/* One round of requests to the car into one stored line; the car's clock; its fault codes. */
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "logger.h"

static const char *TAG = "main";

int read_round(const cfg_t *c, uint32_t round, sample_t *x)
{
    static round_t r;
    static char line[4640], miss[700];           /* miss: why values are missing, for the app, not the card */
    if (!round) memset(&r, 0, sizeof r);
    memset(x, 0, sizeof *x);
    x->dev_ms = dev_ms();
    size_t h = (size_t)snprintf(line, sizeof line, "S %lld ", (long long)x->dev_ms), cap = sizeof line - h;
    char *f = line + h;
    int answered = round_read(&r, round, can_query, f, cap, miss, sizeof miss, x);
    if (miss[0]) {
        ESP_LOGW(TAG, "no value: %s", miss);
        ble_say("miss %lld %s", (long long)x->dev_ms, miss);
    }
    if (!x->has_soc) return answered;
    size_t n = lp_field(f, cap, strlen(f), "vbat_v", vbat_read());
    if (round % 7 == 0) n = lp_field(f, cap, n, "round_ms", (double)(dev_ms() - x->dev_ms));   /* how long reading takes: 14 bytes, so not always */
    if (v2x_on(c)) v2x_round_fields(f, cap, n);
    if (!storage_append(line) && storage_has_card()) ESP_LOGE(TAG, "card write failed");
    ble_send_round(line);
    return answered;
}

/* The car's own clock (OCU, 22 22 B3, UTC) as a time reference: drives without WLAN or app can be
 * dated too. Like the server's Date header, one reference per ten minutes; until it gives one, every 30 s,
 * as a short trip needs it early: an OCU that just woke is silent (costs 0.3 s) or has no time yet. */
void car_clock(uint32_t epoch)
{
    static const pf_addr_t ocu = { "OCU", 0x17FC00BAu, 0x17FE00BAu, true };
    static const uint8_t req[3] = { 0x22, 0x22, 0xB3 };
    static int64_t next_due;
    const uint8_t *pl; size_t pn;
    int64_t t = dev_ms();
    if (t < next_due) return;
    next_due = t + 30000;
    if (can_query(&ocu, req, sizeof req, &pl, &pn) != Q_OK) return;
    int64_t utc = meb_car_utc_ms(pl, pn);
    if (utc < 0) { ESP_LOGW(TAG, "car clock not set yet"); return; }
    next_due = t + TIME_REF_EVERY_MS;
    storage_add_sync(epoch, (t + dev_ms()) / 2, utc);    /* the answer took a while (response pending) */
}

/* Read only: 19 02 asks, nothing is ever cleared. A unit with more than 127 codes does not fit ISOTP_MAX
 * and reports "none". */
void read_faults(void)
{
    static const uint8_t req[3] = { 0x19, 0x02, 0x0D };     /* reportDTCByStatusMask: active, pending, confirmed */
    unsigned codes = 0, answered = 0;
    for (size_t i = 0; i < profile_meb.naddrs; i++) {
        const pf_addr_t *a = &profile_meb.addrs[i];
        const uint8_t *pl; size_t pn;
        int r = can_query(a, req, sizeof req, &pl, &pn);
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
