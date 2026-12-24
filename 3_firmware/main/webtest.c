/* CAN test build only: the chip opens its own WLAN ("OBD2-Test"), the phone opens http://192.168.4.1
 * and sees live whether the bus is alive and the car answers. */
#include "sdkconfig.h"
#ifdef CONFIG_LOGGER_CAN_TEST
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_http_server.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_wifi.h"
#include "can_drv.h"
#include "logger.h"

static const char *TAG = "main";   /* the CAN test logs as the main program */

#define LINES 30
#define LEN   110
static char werr[300] = "begin";
static char ring[LINES][LEN];
static unsigned head;
static int r_ok, r_neg, r_none; static unsigned r_n;
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

static void web_log(const char *fmt, ...)
{
    char b[LEN]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    portENTER_CRITICAL(&mux);
    snprintf(ring[head++ % LINES], LEN, "%s", b);
    portEXIT_CRITICAL(&mux);
}

static void web_round(unsigned n, int ok, int neg, int none) { ESP_LOGI("web", "wifi init: %s", werr); r_n = n; r_ok = ok; r_neg = neg; r_none = none; }

static esp_err_t page(httpd_req_t *r)
{
    static const char h[] =
        "<!doctype html><meta name=viewport content='width=device-width,initial-scale=1'>"
        "<body style='font:16px -apple-system,sans-serif;margin:12px'><div id=b style='padding:14px;border-radius:10px;font-size:22px;color:#fff;background:#888'>...</div>"
        "<pre id=t style='font-size:12px;white-space:pre-wrap'></pre><script>"
        "async function f(){try{const r=await fetch('/s');const s=await r.text();const i=s.indexOf('\n');const h=s.slice(0,i).split('|');"
        "b.style.background=h[0];b.textContent=h[1];t.textContent=s.slice(i+1)}catch(e){b.style.background='#888';b.textContent='no connection to the logger'}setTimeout(f,1000)}f()"
        "</script>";
    return httpd_resp_send(r, h, sizeof h - 1);
}

static esp_err_t status(httpd_req_t *r)
{
    can_diag_t d; candrv_diag(&d);
    char *o = malloc(LINES * LEN + 400);
    if (!o) return ESP_FAIL;
    const char *col, *msg;
    if (!d.up)                      { col = "#c00"; msg = "CAN controller not running"; }
    else if (r_ok > 0)              { col = "#080"; msg = "CAR ANSWERS"; }
    else if (d.rx_total > 0)        { col = "#d80"; msg = "bus active, car not answering"; }
    else                            { col = "#c00"; msg = "no traffic on the bus"; }
    int n = snprintf(o, 400, "%s|%s\nrunning for %us | frames received: %u | error counters TX %u / RX %u | bus errors %u | state %d\nround %u: %d ok, %d negative, %d silent\n\n",
                     col, msg, (unsigned)(esp_timer_get_time() / 1000000), (unsigned)d.rx_total, d.tec, d.rec, (unsigned)d.bus_err, d.state, r_n, r_ok, r_neg, r_none);
    portENTER_CRITICAL(&mux);
    unsigned cnt = head < LINES ? head : LINES;
    for (unsigned i = head - cnt; i != head; i++) n += snprintf(o + n, LINES * LEN + 400 - n, "%s\n", ring[i % LINES]);
    portEXIT_CRITICAL(&mux);
    httpd_resp_set_type(r, "text/plain; charset=utf-8");
    httpd_resp_send(r, o, n);
    free(o);
    return ESP_OK;
}

static void web_run(void);
static void web_task(void *a)
{
    vTaskDelay(pdMS_TO_TICKS(3000));
    web_run();
    vTaskDelete(NULL);
}

static void web_start(void) { xTaskCreate(web_task, "web", 6144, NULL, 4, NULL); }

static void web_run(void)
{
    esp_err_t e;
#define CK(x) do { e = (x); if (e != ESP_OK) { snprintf(werr + strlen(werr), sizeof werr - strlen(werr), " %s=%s", #x, esp_err_to_name(e)); ESP_LOGE("web", "%s -> %s", #x, esp_err_to_name(e)); web_log("%s -> %s", #x, esp_err_to_name(e)); } } while (0)
    CK(esp_netif_init());
    CK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_ap();
    wifi_init_config_t wi = WIFI_INIT_CONFIG_DEFAULT();
    CK(esp_wifi_init(&wi));
    wifi_config_t ap = { .ap = { .ssid = "OBD2-Test", .ssid_len = 9, .channel = 6, .password = "obd2test",
                                 .max_connection = 2, .authmode = WIFI_AUTH_WPA2_PSK,
#ifdef CONFIG_ESP_WIFI_BSS_MAX_IDLE_SUPPORT
                                 .bss_max_idle_cfg = { .period = WIFI_AP_DEFAULT_MAX_IDLE_PERIOD, .protected_keep_alive = 1 },
#endif
                                 .gtk_rekey_interval = 3600 } };
    CK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    CK(esp_wifi_set_mode(WIFI_MODE_AP));
    CK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    snprintf(werr + strlen(werr), sizeof werr - strlen(werr), " cfg-done");
    CK(esp_wifi_start());
    snprintf(werr + strlen(werr), sizeof werr - strlen(werr), " started");
    wifi_config_t rd; esp_wifi_get_config(WIFI_IF_AP, &rd);
    ESP_LOGI("web", "AP ssid now: %s", (char *)rd.ap.ssid);
    snprintf(werr + strlen(werr), sizeof werr - strlen(werr), " ssid=%s", (char *)rd.ap.ssid);
    httpd_handle_t h; httpd_config_t c = HTTPD_DEFAULT_CONFIG();
    if (httpd_start(&h, &c) != ESP_OK) return;
    httpd_uri_t u1 = { .uri = "/", .method = HTTP_GET, .handler = page };
    httpd_uri_t u2 = { .uri = "/s", .method = HTTP_GET, .handler = status };
    httpd_register_uri_handler(h, &u1);
    httpd_register_uri_handler(h, &u2);
}

/* Test build: no card, no WLAN, no sleep, no voltage check. Asks every query once per round and
 * prints the outcome of each on the serial console. */
#define TLOGI(...) do { ESP_LOGI(TAG, __VA_ARGS__); web_log(__VA_ARGS__); } while (0)
#define TLOGW(...) do { ESP_LOGW(TAG, __VA_ARGS__); web_log(__VA_ARGS__); } while (0)
#define TLOGE(...) do { ESP_LOGE(TAG, __VA_ARGS__); web_log(__VA_ARGS__); } while (0)
void can_test(const cfg_t *c)
{
    web_start();
    const pf_profile_t *p = &profile_meb;
    TLOGW("CAN TEST - no card, no sleep; %u queries per round", (unsigned)p->nqueries);
    if (!can_start(c->can_pad)) { for (;;) { TLOGE("CAN did not start"); vTaskDelay(pdMS_TO_TICKS(5000)); } }
    for (uint32_t round = 1;; round++) {
        int ok = 0, neg = 0, none = 0;
        led_rgb(0, 6, 0);
        for (size_t qi = 0; qi < p->nqueries; qi++) {
            const pf_query_t *q = &p->queries[qi];
            const pf_addr_t *a = &p->addrs[q->addr];
            const uint8_t *pl; size_t pn;
            int r = can_query(a, q->req, sizeof q->req, &pl, &pn);
            if (r == Q_OK) {
                ok++;
                char b[160]; size_t n = 0; b[0] = 0;
                for (uint8_t k = 0; k < q->nvals && n < sizeof b - 40; k++) {
                    double v;
                    if (pf_decode(&q->vals[k], pl, pn, &v)) n += snprintf(b + n, sizeof b - n, " %s=%.3f", q->vals[k].name, v);
                }
                TLOGI("%s %02X%02X%02X OK%s", a->name, q->req[0], q->req[1], q->req[2], b);
            } else if (r == Q_NEGATIVE) {
                neg++;
                TLOGW("%s %02X%02X%02X negative response", a->name, q->req[0], q->req[1], q->req[2]);
            } else {
                none++;
                TLOGW("%s %02X%02X%02X %s", a->name, q->req[0], q->req[1], q->req[2], r == Q_TX_FAILED ? "TX FAILED (no ACK on the bus?)" : "no answer");
                if (q->required) break;     /* car asleep or bus not connected: do not fire the rest */
            }
        }
        led_rgb(0, 0, 0);
        web_round(round, ok, neg, none);
        TLOGI("round %u: %d ok, %d negative, %d silent", (unsigned)round, ok, neg, none);
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}
#endif
