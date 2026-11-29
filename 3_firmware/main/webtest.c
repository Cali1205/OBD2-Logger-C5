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

#define LINES 30
#define LEN   110
static char werr[300] = "begin";
static char ring[LINES][LEN];
static unsigned head;
static int r_ok, r_neg, r_none; static unsigned r_n;
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

void web_log(const char *fmt, ...)
{
    char b[LEN]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    portENTER_CRITICAL(&mux);
    snprintf(ring[head++ % LINES], LEN, "%s", b);
    portEXIT_CRITICAL(&mux);
}

void web_round(unsigned n, int ok, int neg, int none) { ESP_LOGI("web", "wifi init: %s", werr); r_n = n; r_ok = ok; r_neg = neg; r_none = none; }

static esp_err_t page(httpd_req_t *r)
{
    static const char h[] =
        "<!doctype html><meta name=viewport content='width=device-width,initial-scale=1'>"
        "<body style='font:16px -apple-system,sans-serif;margin:12px'><div id=b style='padding:14px;border-radius:10px;font-size:22px;color:#fff;background:#888'>...</div>"
        "<pre id=t style='font-size:12px;white-space:pre-wrap'></pre><script>"
        "async function f(){try{const r=await fetch('/s');const s=await r.text();const i=s.indexOf('\n');const h=s.slice(0,i).split('|');"
        "b.style.background=h[0];b.textContent=h[1];t.textContent=s.slice(i+1)}catch(e){b.style.background='#888';b.textContent='keine Verbindung zum Logger'}setTimeout(f,1000)}f()"
        "</script>";
    return httpd_resp_send(r, h, sizeof h - 1);
}

static esp_err_t status(httpd_req_t *r)
{
    can_diag_t d; candrv_diag(&d);
    char *o = malloc(LINES * LEN + 400);
    if (!o) return ESP_FAIL;
    const char *col, *msg;
    if (!d.up)                      { col = "#c00"; msg = "CAN-Controller laeuft nicht"; }
    else if (r_ok > 0)              { col = "#080"; msg = "AUTO ANTWORTET"; }
    else if (d.rx_total > 0)        { col = "#d80"; msg = "Bus aktiv, Auto antwortet nicht"; }
    else                            { col = "#c00"; msg = "Kein Verkehr auf dem Bus"; }
    int n = snprintf(o, 400, "%s|%s\nlaeuft seit %us | Rahmen empfangen: %u | Fehlerzaehler TX %u / RX %u | Busfehler %u | Zustand %d\nRunde %u: %d ok, %d negativ, %d still\n\n",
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

void web_start(void) { xTaskCreate(web_task, "web", 6144, NULL, 4, NULL); }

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
#endif
