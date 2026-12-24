/* jolt's live view: the newest point, sent while a WLAN is up (jolt.c in core builds the body). */
#include <stdio.h>
#include "esp_log.h"
#include "net_priv.h"

static const char *TAG = "net";

/* the newest point for jolt, handed over by the main task */
static report_t rep;
static portMUX_TYPE rep_mux = portMUX_INITIALIZER_UNLOCKED;
static bool jolt_refused;
int64_t net_last_report_ms = -1;

bool jolt_on(void) { return net_cfg->jolt_url[0] && net_cfg->jolt_token[0] && !jolt_refused; }

/* jolt's live report (backend/app/live/sources/jolt.py): only while the WLAN is up anyway, never a scan for it */
void report_once(void)
{
    if (!jolt_on() || !wifi_has_ip()) return;
    report_t r;
    portENTER_CRITICAL(&rep_mux); r = rep; rep.fresh = false; portEXIT_CRITICAL(&rep_mux);
    if (!r.fresh || dev_ms() - r.dev_ms > 2000LL * net_cfg->jolt_every_s) return;
    char body[400];
    size_t n = jolt_body(body, sizeof body, net_cfg->jolt_token, &r);
    if (!n) return;
    static char url[160];
    snprintf(url, sizeof url, "%s/api/live/report", net_cfg->jolt_url);
    int st = http_do(url, true, body, n, NULL, "application/json");
    if (st == 200) net_last_report_ms = dev_ms();
    else if (st == 401) {
        /* a wrong token stays wrong; jolt throttles repeated attempts, so stop until the next start */
        jolt_refused = true;
        ESP_LOGW(TAG, "jolt does not know this logger token - no more reports until restart");
    }
    else ESP_LOGW(TAG, "jolt report: status %d", st);
}

void net_report(const sample_t *x, bool charging)
{
    if (!net_cfg || !x->has_gps || !x->has_soc) return;      /* jolt needs both */
    portENTER_CRITICAL(&rep_mux);
    rep = (report_t){ .fresh = true, .has_speed = x->has_speed, .has_temp = x->has_temp, .charging = charging,
                      .dev_ms = x->dev_ms, .lat = x->lat, .lon = x->lon, .soc = x->soc, .speed = x->speed, .temp = x->outside_c };
    portEXIT_CRITICAL(&rep_mux);
}
