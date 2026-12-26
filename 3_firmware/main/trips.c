/* Running trips and charges: their summaries, and the copy in NVS that survives a lost supply. */
#include <stdio.h>
#include <stdlib.h>
#include "esp_log.h"
#include "nvs.h"
#include "logger.h"

static const char *TAG = "main";
static char sline[600];
static char v[sizeof sline + 8];           /* the entry in NVS, on its way there or back */

/* A logger on a USB socket loses its supply with the car, before it can close a running trip. So the
 * trip is copied to NVS every half minute ("<epoch> T|C <start_ms> <fields>"), and the next start closes it. */
void keep_open(const sess_t *s, uint32_t epoch, bool now)
{
    static int64_t last, kept_start; static bool kept;
    size_t n = s ? sess_peek(s, v + 4, sizeof v - 4) : 0;
    int64_t start = s && s->charge.active ? s->charge.start_ms : s ? s->trip.start_ms : -1;
    if (!n && !kept) return;
    if (n && !now && kept && start == kept_start && dev_ms() - last < 30000) return;   /* a new trip is written at once */
    nvs_handle_t h;
    if (nvs_open("logger", NVS_READWRITE, &h) != ESP_OK) return;
    if (n) { kept_add_utc(v + 4, sizeof v - 4, storage_utc_offset()); snprintf(v, 5, "%03X", (unsigned)epoch); v[3] = ' '; nvs_set_str(h, "open", v); }
    else nvs_erase_key(h, "open");
    nvs_commit(h); nvs_close(h);
    kept = n; last = dev_ms(); kept_start = start;
}

void close_left_open(void)
{
    size_t len = sizeof v; nvs_handle_t h;
    if (nvs_open("logger", NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_get_str(h, "open", v, &len) == ESP_OK) {
        uint32_t e = (uint32_t)strtoul(v, NULL, 16);
        if (len > 7 && v[3] == ' ' && (v[4] == 'T' || v[4] == 'C') && v[5] == ' ') {
            ESP_LOGW(TAG, "the supply went away during a %s - closed now", v[4] == 'T' ? "trip" : "charge");
            storage_set_epoch(e);                /* into that power-on's file, whose clock it uses */
            ble_keep(e, v + 4);                  /* with the start date, the stored line without */
            kept_strip_utc(v + 4);
            storage_append(v + 4);
            storage_rotate();
        }
        nvs_erase_key(h, "open"); nvs_commit(h);
    }
    nvs_close(h);
}

/* one summary line: stored and to the app */
static void put_summary(void)
{
    storage_append(sline);
    kept_add_utc(sline, sizeof sline, storage_utc_offset());     /* for the app only */
    ble_send_round(sline);
}

/* a running trip or charge ends here: summary to the card and to the app */
void close_sessions(sess_t *s, uint32_t epoch)
{
    if (!s) return;
    while (sess_flush(s, sline, sizeof sline)) put_summary();
    keep_open(s, epoch, true);
    ble_session(-1, -1);
}

void sessions_feed(sess_t *s, const sample_t *x)
{
    size_t n;
    while ((n = sess_feed(s, x, sline, sizeof sline))) { put_summary(); ESP_LOGI(TAG, "%s", sline); }
}
