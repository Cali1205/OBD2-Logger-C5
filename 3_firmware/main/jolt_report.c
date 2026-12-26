/* jolt's live view: the newest point, sent through the phone or while a WLAN is up (jolt.c in core builds the body). */
#include <stdio.h>
#include "esp_log.h"
#include "net_priv.h"

static const char *TAG = "net";

/* the newest point for jolt, handed over by the main task */
static report_t rep;
static portMUX_TYPE rep_mux = portMUX_INITIALIZER_UNLOCKED;
static bool jolt_refused;
static int64_t tried_ms;                        /* when a report last set out */
int64_t net_last_report_ms = -1;

bool jolt_on(void) { return net_cfg->jolt_url[0] && net_cfg->jolt_token[0] && !jolt_refused; }

bool jolt_by_phone(void) { return net_cfg->jolt_url[0] && (ble_relay() & RELAY_JOLT); }

/* jolt's live report (backend/app/live/sources/jolt.py): through the phone, else only while the WLAN is up anyway,
 * never a scan for it */
void report_once(void)
{
    bool phone = jolt_by_phone();
    if (!phone && (!jolt_on() || !wifi_has_ip())) return;
    report_t r;
    portENTER_CRITICAL(&rep_mux); r = rep; rep.fresh = false; portEXIT_CRITICAL(&rep_mux);
    if (!r.fresh || dev_ms() - r.dev_ms > 2000LL * net_cfg->jolt_every_s) return;
    char body[400];
    size_t n = jolt_body(body, sizeof body, phone ? "" : net_cfg->jolt_token, &r);   /* the logger's token stays here */
    if (!n) return;
    static char url[160];
    snprintf(url, sizeof url, "%s/api/live/report", net_cfg->jolt_url);
    tried_ms = dev_ms();
    int st = -1;
    char why[96];
    if (!phone) st = http_do(url, true, body, n, NULL, "application/json");
    else if (!ble_up(RELAY_JOLT, url, body, n, net_phone_go, &st, why, sizeof why)) st = -1;
    if (st == 200) net_last_report_ms = dev_ms();
    else if (st == 401 && !phone) {                     /* through the phone it is the app's token: its business */
        /* a wrong token stays wrong; jolt throttles repeated attempts, so stop until the next start */
        jolt_refused = true;
        ESP_LOGW(TAG, "jolt does not know this logger token - no more reports until restart");
    }
    else ESP_LOGW(TAG, "jolt report: status %d", st);
}

void report_due(void) { if (dev_ms() - tried_ms >= net_cfg->jolt_every_s * 1000LL) report_once(); }

void net_report(const sample_t *x, bool charging)
{
    if (!net_cfg || !x->has_gps || !x->has_soc) return;      /* jolt needs both */
    portENTER_CRITICAL(&rep_mux);
    rep = (report_t){ .fresh = true, .has_speed = x->has_speed, .has_temp = x->has_temp, .charging = charging,
                      .dev_ms = x->dev_ms, .lat = x->lat, .lon = x->lon, .soc = x->soc, .speed = x->speed, .temp = x->outside_c };
    portEXIT_CRITICAL(&rep_mux);
}
