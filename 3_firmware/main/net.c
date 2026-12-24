/* WLAN (home network or phone hotspot, whichever known one is in range) and the upload to InfluxDB 3.
 * Real time comes from the Date header of the server's answers - no SNTP, the device clock is never set. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_system.h"
#include <strings.h>
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "logger.h"

static const char *TAG = "net";
#define BIT_IP BIT0
#define BIT_DOWN BIT1

static EventGroupHandle_t eg;
static TaskHandle_t task;
static const cfg_t *cfg;
static uint32_t epoch;
static volatile uint32_t req_gen, done_gen, scan_gen, scan_done;
static volatile bool stopping, wifi_up, held, busy;
static volatile bool road_req;                  /* the next upload attempt searches 2.4 GHz only */
/* With Car2X on, WLAN only gets short windows while the car stands: look briefly, then give the radio back */
static int join_ms(void) { return cfg && cfg->car2x ? 8000 : 15000; }
static int last_ap_ms(void) { return cfg && cfg->car2x ? 4000 : 6000; }
static int http_ms(void) { return cfg && cfg->car2x ? 8000 : 15000; }
static int64_t last_sync_dev = -1;
static char cur_ssid[33];
static int64_t last_ok_ms = -1;
static volatile uint8_t last_reason;          /* why the last connection dropped or failed */
static char problem[80];                       /* the last failed attempt, for the app; empty after a success */

/* the newest point for jolt, handed over by the main task */
static report_t rep;
static portMUX_TYPE rep_mux = portMUX_INITIALIZER_UNLOCKED;
static bool jolt_refused;
static int64_t last_report_ms = -1;

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        last_reason = ((wifi_event_sta_disconnected_t *)data)->reason;
        xEventGroupClearBits(eg, BIT_IP); xEventGroupSetBits(eg, BIT_DOWN);
    }
    else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) { xEventGroupClearBits(eg, BIT_DOWN); xEventGroupSetBits(eg, BIT_IP); }
}

static void wifi_off(void)
{
    if (wifi_up) { esp_wifi_disconnect(); esp_wifi_stop(); wifi_up = false; }
    cur_ssid[0] = 0;
    xEventGroupClearBits(eg, BIT_IP);
}

/* every network in sight on the band given (NULL: both bands); the caller frees the list */
static wifi_ap_record_t *scan(uint16_t *n, const wifi_scan_config_t *sc)
{
    *n = 0;
    if (!wifi_up) { if (esp_wifi_start() != ESP_OK) return NULL; wifi_up = true; }
    int64_t t0 = dev_ms();
    if (esp_wifi_scan_start(sc, true) != ESP_OK || esp_wifi_scan_get_ap_num(n) != ESP_OK || !*n) { *n = 0; return NULL; }
    ESP_LOGI(TAG, "scan: %u networks in %lld ms", (unsigned)*n, (long long)(dev_ms() - t0));
    wifi_ap_record_t *recs = calloc(*n, sizeof *recs);
    if (!recs) { esp_wifi_clear_ap_list(); *n = 0; return NULL; }
    if (esp_wifi_scan_get_ap_records(n, recs) != ESP_OK) *n = 0;
    return recs;
}

static const char *auth_name(wifi_auth_mode_t a)
{
    switch (a) {
    case WIFI_AUTH_OPEN: return "open";
    case WIFI_AUTH_WEP: return "wep";
    case WIFI_AUTH_WPA3_PSK: return "wpa3";
    case WIFI_AUTH_WPA2_WPA3_PSK: return "wpa2/3";
    case WIFI_AUTH_WPA2_ENTERPRISE: case WIFI_AUTH_WPA3_ENTERPRISE: case WIFI_AUTH_WPA2_WPA3_ENTERPRISE: return "enterprise";
    default: return "wpa2";
    }
}

static const char *reason_text(uint8_t r)
{
    switch (r) {
    case 0: return "no IP address from the network";
    case WIFI_REASON_AUTH_EXPIRE: case WIFI_REASON_MIC_FAILURE: case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_AUTH_FAIL: case WIFI_REASON_HANDSHAKE_TIMEOUT: return "password wrong?";
    case WIFI_REASON_NO_AP_FOUND: return "not found";
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY: case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD: return "security type not supported";
    case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD: return "signal too weak";
    default: return "refused";
    }
}

/* the app asked which networks the logger sees: "wifi <rssi> <channel> <security> <ssid>" each, then "wifi-end <count>" */
static void scan_report(void)
{
    uint16_t n;
    wifi_ap_record_t *recs = scan(&n, NULL);
    unsigned shown = 0;
    for (uint16_t i = 0; i < n; i++) {
        const char *ssid = (const char *)recs[i].ssid;
        bool ok = ssid[0];
        for (const char *c = ssid; *c; c++) if ((unsigned char)*c < 0x20) ok = false;   /* one line each */
        if (!ok) continue;
        ble_say("wifi %d %u %s %s", recs[i].rssi, recs[i].primary, auth_name(recs[i].authmode), ssid);
        shown++;
    }
    free(recs);
    ble_say("wifi-end %u", shown);
    if (!(xEventGroupGetBits(eg) & BIT_IP)) wifi_off();
}

/* the access point of the last connection: tried first, without a scan (a scan of both bands takes up to 20 s) */
static int last_pick = -1;
static uint8_t last_bssid[6], last_chan;

static bool join(int pick, const uint8_t *bssid, uint8_t chan, int wait_ms)
{
    if (!wifi_up) { if (esp_wifi_start() != ESP_OK) return false; wifi_up = true; }
    wifi_config_t wc = { 0 };
    strlcpy((char *)wc.sta.ssid, cfg->wifi_ssid[pick], sizeof wc.sta.ssid);
    strlcpy((char *)wc.sta.password, cfg->wifi_pass[pick], sizeof wc.sta.password);
    /* that access point: left to itself the driver takes the first one with the name, in a mesh often the weakest */
    wc.sta.bssid_set = true; memcpy(wc.sta.bssid, bssid, 6); wc.sta.channel = chan;
    esp_wifi_set_config(WIFI_IF_STA, &wc);
    xEventGroupClearBits(eg, BIT_DOWN);
    last_reason = 0;
    if (esp_wifi_connect() != ESP_OK) return false;
    EventBits_t b = xEventGroupWaitBits(eg, BIT_IP | BIT_DOWN, pdFALSE, pdFALSE, pdMS_TO_TICKS(wait_ms));
    if (!(b & BIT_IP)) { esp_wifi_disconnect(); return false; }
    problem[0] = 0;
    strlcpy(cur_ssid, cfg->wifi_ssid[pick], sizeof cur_ssid);
    last_pick = pick; memcpy(last_bssid, bssid, 6); last_chan = chan;
    return true;
}

static bool connect_known(bool road)
{
    if (xEventGroupGetBits(eg) & BIT_IP) return true;
    if (last_pick >= 0 && cfg->wifi_ssid[last_pick][0]) {
        int64_t t0 = dev_ms();
        if (join(last_pick, last_bssid, last_chan, last_ap_ms())) {
            ESP_LOGI(TAG, "back on %s without a scan (%lld ms)", cur_ssid, (long long)(dev_ms() - t0));
            return true;
        }
    }
    /* 2.4 GHz first (about 2 s); the 5 GHz band, mostly passive and about 20 s, only if no known network is there */
    static const wifi_scan_config_t band[] = {
        { .channel_bitmap = { .ghz_2_channels = 0x7FFE, .ghz_5_channels = 1 } },
        { .channel_bitmap = { .ghz_2_channels = 1, .ghz_5_channels = 0x1FFFFFFE } },
    };
    uint16_t n = 0, seen = 0;
    int pick = -1, best = -1000;
    uint8_t bssid[6]; uint8_t chan = 0;
    for (int b = 0; b < (road ? 1 : 2) && pick < 0; b++) {   /* on the road: no 20 s for a hotspot on 5 GHz */
        wifi_ap_record_t *recs = scan(&n, &band[b]);
        if (!wifi_up) return false;
        seen += n;
        for (int r = 0; r < n; r++) {
            for (int k = 0; k < CFG_WIFI_MAX; k++) {
                if (cfg->wifi_ssid[k][0] && !strcmp((const char *)recs[r].ssid, cfg->wifi_ssid[k]) && recs[r].rssi > best) {
                    best = recs[r].rssi; pick = k; memcpy(bssid, recs[r].bssid, 6); chan = recs[r].primary;
                }
            }
        }
        free(recs);
    }
    n = seen;
    if (pick < 0) {
        snprintf(problem, sizeof problem, "none of the known WiFis in sight (%u networks seen)", (unsigned)n);
        ESP_LOGW(TAG, "%s", problem);
        wifi_off(); return false;
    }
    if (!join(pick, bssid, chan, join_ms())) {
        ESP_LOGW(TAG, "%s in range, but no connection (reason %u)", cfg->wifi_ssid[pick], last_reason);
        snprintf(problem, sizeof problem, "%s: %s", cfg->wifi_ssid[pick], reason_text(last_reason));
        wifi_off(); return false;
    }
    ESP_LOGI(TAG, "connected to %s (channel %u, %d dBm)", cfg->wifi_ssid[pick], chan, best);
    return true;
}

typedef struct { char date[48], body[96]; size_t partial; } resp_t;   /* body: its start, for the log */

static esp_err_t on_http(esp_http_client_event_t *e)
{
    resp_t *r = e->user_data;
    if (!r) return ESP_OK;
    if (e->event_id == HTTP_EVENT_ON_HEADER && !strcasecmp(e->header_key, "Date")) {
        snprintf(r->date, sizeof r->date, "%s", e->header_value);
    } else if (e->event_id == HTTP_EVENT_ON_DATA) {
        r->partial = influx_scan(r->partial, e->data, (size_t)e->data_len);
        size_t n = strlen(r->body);
        snprintf(r->body + n, sizeof r->body - n, "%.*s", e->data_len, (const char *)e->data);
    }
    return ESP_OK;
}

static void record_date(const resp_t *resp, int64_t t1)
{
    int64_t utc = resp->date[0] ? http_date_parse(resp->date) : -1;
    /* one reference per ten minutes is plenty; the header has a resolution of one second */
    if (utc > 0 && (last_sync_dev < 0 || t1 - last_sync_dev > 600000)) {
        storage_add_sync(epoch, t1, utc * 1000 + 500);
        last_sync_dev = t1;
    }
}

/* returns the HTTP status, or -1 if the exchange failed. Every answer with a Date header is a time reference. */
/* auth: value of the Authorization header or NULL - each server gets only its own secret */
static int http_do(const char *url, bool is_post, const char *body, size_t len, const char *auth, const char *ctype)
{
    resp_t resp = { 0 };
    esp_http_client_config_t hc = { .url = url, .method = is_post ? HTTP_METHOD_POST : HTTP_METHOD_GET, .timeout_ms = http_ms(),
                                    .event_handler = on_http, .user_data = &resp, .crt_bundle_attach = esp_crt_bundle_attach };
    esp_http_client_handle_t h = esp_http_client_init(&hc);
    if (!h) return -1;
    if (auth) esp_http_client_set_header(h, "Authorization", auth);
    if (is_post) {
        esp_http_client_set_header(h, "Content-Type", ctype);
        esp_http_client_set_post_field(h, body, (int)len);
    }
    esp_err_t err = esp_http_client_perform(h);
    int64_t t1 = dev_ms();
    int status = err == ESP_OK ? esp_http_client_get_status_code(h) : -1;
    if (err != ESP_OK) ESP_LOGW(TAG, "%s: %s", url, esp_err_to_name(err));
    esp_http_client_cleanup(h);
    record_date(&resp, t1);
    return status;
}

static const char *influx_auth(void)
{
    static char auth[200];
    if (!cfg->influx_token[0]) return NULL;
    snprintf(auth, sizeof auth, "Bearer %s", cfg->influx_token);
    return auth;
}

/* Persistent HTTP/1.1 Keep-Alive session: one TLS handshake serves /health and every upload batch
 * (~100 ms per batch instead of ~2 s for a fresh handshake each time). */
typedef struct {
    esp_http_client_handle_t h;
    resp_t resp;
    int batches;
} influx_up_t;

static bool post_lp(const char *body, size_t len, void *ctx)
{
    if (held || stopping) return false;
    influx_up_t *u = ctx;
    u->resp = (resp_t){ 0 };
    esp_http_client_set_post_field(u->h, body, (int)len);
    esp_err_t err = esp_http_client_perform(u->h);
    if (err != ESP_OK && !held && !stopping) {
        /* the server may have closed an idle keep-alive socket: reopen once */
        esp_http_client_close(u->h);
        u->resp = (resp_t){ 0 };
        err = esp_http_client_perform(u->h);
    }
    int64_t t1 = dev_ms();
    int st = err == ESP_OK ? esp_http_client_get_status_code(u->h) : -1;
    if (err != ESP_OK) ESP_LOGW(TAG, "write_lp: %s", esp_err_to_name(err));
    record_date(&u->resp, t1);
    if (influx_written(st, u->resp.partial, u->resp.body)) {
        if (st == 400) ESP_LOGW(TAG, "InfluxDB rejected part of a batch (400): %s", u->resp.body);
        u->batches++;
        return true;
    }
    ESP_LOGW(TAG, "upload failed, status %d %s", st, st < 0 ? "" : u->resp.body);
    return false;
}

static bool jolt_on(void) { return cfg->jolt_url[0] && cfg->jolt_token[0] && !jolt_refused; }

static void run_once(bool road)
{
    bool any = false;                                   /* network 1 may be empty while 3 is set */
    for (int k = 0; k < CFG_WIFI_MAX; k++) any = any || cfg->wifi_ssid[k][0];
    if (!any || (!cfg->influx_url[0] && !jolt_on())) return;
    if (!connect_known(road) || !cfg->influx_url[0] || stopping) return;
    static char url[384];
    const char *auth = influx_auth();
    influx_up_t u = { 0 };
    snprintf(url, sizeof url, "%s/health", cfg->influx_url);
    esp_http_client_config_t hc = { .url = url, .method = HTTP_METHOD_GET, .timeout_ms = http_ms(),
                                    .keep_alive_enable = true, .event_handler = on_http, .user_data = &u.resp,
                                    .crt_bundle_attach = esp_crt_bundle_attach };
    u.h = esp_http_client_init(&hc);
    if (!u.h) return;
    if (auth) esp_http_client_set_header(u.h, "Authorization", auth);
    if (last_sync_dev < 0) {
        esp_err_t err = esp_http_client_perform(u.h);
        int64_t t1 = dev_ms();
        int st = err == ESP_OK ? esp_http_client_get_status_code(u.h) : -1;
        record_date(&u.resp, t1);
        if (st < 0) { ESP_LOGW(TAG, "server not reachable (%s)", esp_err_to_name(err)); esp_http_client_cleanup(u.h); return; }
        /* 403: the token is known but may not read /health - normal for a token that may only write */
        if (st == 401) ESP_LOGW(TAG, "InfluxDB does not know the token (401) - uploads will fail");
        else ESP_LOGI(TAG, "InfluxDB reachable, token %s (%d)", st == 403 ? "known" : "accepted", st);
    }
    if (last_sync_dev < 0) { ESP_LOGW(TAG, "server sends no Date header - cannot timestamp"); esp_http_client_cleanup(u.h); return; }
    char db[3 * sizeof cfg->influx_db];
    url_encode(db, sizeof db, cfg->influx_db);
    snprintf(url, sizeof url, "%s/api/v3/write_lp?db=%s&precision=millisecond&no_sync=true", cfg->influx_url, db);
    esp_http_client_set_url(u.h, url);
    esp_http_client_set_method(u.h, HTTP_METHOD_POST);
    esp_http_client_set_header(u.h, "Content-Type", "text/plain; charset=utf-8");
    if (stopping) { esp_http_client_cleanup(u.h); return; }   /* the card is about to go */
    storage_rotate();
    int64_t t0 = dev_ms();
    bool ok = storage_upload(cfg, post_lp, &u);
    esp_http_client_cleanup(u.h);
    if (ok) {
        int64_t ms = dev_ms() - t0;
        unsigned heap = (unsigned)(esp_get_minimum_free_heap_size() / 1024);
        ESP_LOGI(TAG, "upload complete (%d batches in %lld ms, heap min %u kB)", u.batches, (long long)ms, heap);
        last_ok_ms = dev_ms();
        /* the upload's own numbers go up with the next one; a single batch right after a recorded upload is
         * mostly that record itself, and recording it again would upload every minute forever */
        static bool recorded;
        if (u.batches > 1 || (u.batches == 1 && !recorded)) {
            char l[96];
            snprintf(l, sizeof l, "U %lld batches=%di,ms=%lldi,heap_min_kb=%ui,road=%di",
                     (long long)t0, u.batches, (long long)ms, heap, road ? 1 : 0);
            recorded = storage_append(l);
        } else recorded = false;
    }
}

/* jolt's live report (backend/app/live/sources/jolt.py): only while the WLAN is up anyway, never a scan for it */
static void report_once(void)
{
    if (!jolt_on() || !(xEventGroupGetBits(eg) & BIT_IP)) return;
    report_t r;
    portENTER_CRITICAL(&rep_mux); r = rep; rep.fresh = false; portEXIT_CRITICAL(&rep_mux);
    if (!r.fresh || dev_ms() - r.dev_ms > 2000LL * cfg->jolt_every_s) return;
    char body[400];
    size_t n = jolt_body(body, sizeof body, cfg->jolt_token, &r);
    if (!n) return;
    static char url[160];
    snprintf(url, sizeof url, "%s/api/live/report", cfg->jolt_url);
    int st = http_do(url, true, body, n, NULL, "application/json");
    if (st == 200) last_report_ms = dev_ms();
    else if (st == 401) {
        /* a wrong token stays wrong; jolt throttles repeated attempts, so stop until the next start */
        jolt_refused = true;
        ESP_LOGW(TAG, "jolt does not know this logger token - no more reports until restart");
    }
    else ESP_LOGW(TAG, "jolt report: status %d", st);
}

void net_report(const sample_t *x, bool charging)
{
    if (!cfg || !x->has_gps || !x->has_soc) return;      /* jolt needs both */
    portENTER_CRITICAL(&rep_mux);
    rep = (report_t){ .fresh = true, .has_speed = x->has_speed, .has_temp = x->has_temp, .charging = charging,
                      .dev_ms = x->dev_ms, .lat = x->lat, .lon = x->lon, .soc = x->soc, .speed = x->speed, .temp = x->outside_c };
    portEXIT_CRITICAL(&rep_mux);
}

/* An iPhone hotspot lets a silent client go after about a minute (seen on the bench): one empty UDP
 * packet to the gateway every 15 s keeps it in. */
#define KEEPALIVE_MS 15000
static void keepalive(void)
{
    static int64_t last;
    if (!(xEventGroupGetBits(eg) & BIT_IP) || dev_ms() - last < KEEPALIVE_MS) return;
    last = dev_ms();
    esp_netif_ip_info_t ip;
    esp_netif_t *nif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (!nif || esp_netif_get_ip_info(nif, &ip) != ESP_OK || !ip.gw.addr) return;
    int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s < 0) return;
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(9), .sin_addr.s_addr = ip.gw.addr };   /* "discard" */
    sendto(s, "", 0, 0, (struct sockaddr *)&to, sizeof to);
    close(s);
}

static void net_task(void *arg)
{
    (void)arg;
    int64_t next_upload = dev_ms() + cfg->upload_every_s * 1000LL;
    while (!stopping) {
        int64_t wait = next_upload - dev_ms();
        if (jolt_on() && wait > cfg->jolt_every_s * 1000LL) wait = cfg->jolt_every_s * 1000LL;
        if ((xEventGroupGetBits(eg) & BIT_IP) && wait > KEEPALIVE_MS) wait = KEEPALIVE_MS;
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait > 0 ? wait : 0));
        if (stopping) break;
        if (held) {                                     /* Car2X has the radio: no scan, no upload, no keepalive */
            wifi_off();
            next_upload = dev_ms() + cfg->upload_every_s * 1000LL;
            done_gen = req_gen;
            scan_done = scan_gen;
            continue;
        }
        if (scan_gen != scan_done) {
            uint32_t sg = scan_gen;
            busy = true;
            scan_report();
            busy = false;
            scan_done = sg;
        }
        if (req_gen != done_gen || dev_ms() >= next_upload) {
            uint32_t gen = req_gen;
            busy = true;
            bool road = road_req;
            road_req = false;
            run_once(road);
            busy = false;
            done_gen = gen;
            next_upload = dev_ms() + cfg->upload_every_s * 1000LL;
        }
        if (!stopping) report_once();
        keepalive();
    }
    wifi_off();
    task = NULL;
    vTaskDelete(NULL);
}

void net_start(const cfg_t *c, uint32_t ep)
{
    cfg = c; epoch = ep;
    eg = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t wic = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wic));
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_STA);
#if CONFIG_SOC_WIFI_SUPPORT_5G
    esp_wifi_set_band_mode(WIFI_BAND_MODE_AUTO);          /* phone hotspots often send on 5 GHz only */
#endif
    xTaskCreate(net_task, "net", 8192, NULL, 4, &task);
}

void net_flush(int timeout_s)
{
    if (!task) return;
    uint32_t want = ++req_gen;
    xTaskNotifyGive(task);
    /* a restart the app asks for does not wait for the upload: what is not through stays */
    for (int i = 0; i < timeout_s * 5 && (int32_t)(done_gen - want) < 0 && !ble_reboot_pending(); i++) vTaskDelay(pdMS_TO_TICKS(200));
}

void net_flush_road(void)
{
    road_req = true;
    net_flush(0);
}

bool net_flush_done(void) { return !task || (int32_t)(done_gen - req_gen) >= 0; }

/* net_hold(true) without waiting: true once the WLAN is off */
bool net_release(void)
{
    held = true;
    if (!task) return true;
    xTaskNotifyGive(task);
    return !busy && !wifi_up;
}

void net_stop(void)
{
    if (!task) return;
    stopping = true;
    xTaskNotifyGive(task);
    /* longer than what may still run: joining a network (about 40 s with a 5 GHz scan) or one HTTP exchange
     * (15 s). The caller takes the card's power next. */
    for (int i = 0; i < 600 && task; i++) vTaskDelay(pdMS_TO_TICKS(100));
}

void net_hold(bool hold)
{
    held = hold;
    if (!task) return;
    xTaskNotifyGive(task);
    for (int i = 0; hold && (busy || wifi_up) && i < 300; i++) vTaskDelay(pdMS_TO_TICKS(100));   /* let a running attempt end */
}

void net_scan(void)
{
    if (!task) { ble_say("wifi-end 0"); return; }
    uint32_t want = ++scan_gen;
    xTaskNotifyGive(task);
    for (int i = 0; i < 150 && (int32_t)(scan_done - want) < 0; i++) vTaskDelay(pdMS_TO_TICKS(200));
}

const char *net_problem(void) { return problem; }

void net_status(char *ssid, size_t cap, int64_t *last_upload_ms, int64_t *last_jolt_ms)
{
    snprintf(ssid, cap, "%s", (eg && (xEventGroupGetBits(eg) & BIT_IP)) ? cur_ssid : "");
    *last_upload_ms = last_ok_ms;
    *last_jolt_ms = last_report_ms;
}
