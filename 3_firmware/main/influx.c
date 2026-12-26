/* The upload to InfluxDB 3, over the WLAN or through the phone, and the HTTP exchanges. Real time comes from
 * the Date header of the servers' answers - no SNTP, the device clock is never set. */
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_system.h"
#include "net_priv.h"

static const char *TAG = "net";
static int http_ms(void) { return net_cfg && net_cfg->car2x ? 8000 : 15000; }
uint32_t net_epoch;
static int64_t last_sync_dev = -1;
int64_t net_last_ok_ms = -1;
static char upload_err[48];                     /* never a URL or token: the app shows it */
static volatile uint32_t taken;
static char url[384];                           /* net task only */

uint32_t net_batches(void) { return taken; }
const char *net_upload_error(void) { return upload_err; }

static void set_upload_error(int status, const char *answer)
{
    if (status < 0) snprintf(upload_err, sizeof upload_err, "no connection to the server");
    else if (status == 400) snprintf(upload_err, sizeof upload_err, "HTTP 400: %.32s", answer);
    else snprintf(upload_err, sizeof upload_err, "HTTP %d", status);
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
    if (utc > 0 && (last_sync_dev < 0 || t1 - last_sync_dev > TIME_REF_EVERY_MS)) {
        storage_add_sync(net_epoch, t1, utc * 1000 + 500);
        last_sync_dev = t1;
    }
}

/* returns the HTTP status, or -1 if the exchange failed. Every answer with a Date header is a time reference. */
/* auth: value of the Authorization header or NULL - each server gets only its own secret */
int http_do(const char *url, bool is_post, const char *body, size_t len, const char *auth, const char *ctype)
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
    if (!net_cfg->influx_token[0]) return NULL;
    snprintf(auth, sizeof auth, "Bearer %s", net_cfg->influx_token);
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
    if (net_held || net_stopping) return false;
    influx_up_t *u = ctx;
    u->resp = (resp_t){ 0 };
    esp_http_client_set_post_field(u->h, body, (int)len);
    esp_err_t err = esp_http_client_perform(u->h);
    if (err != ESP_OK && !net_held && !net_stopping) {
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
        u->batches++; taken++;
        return true;
    }
    if (!net_held && !net_stopping) set_upload_error(st, u->resp.body);
    ESP_LOGW(TAG, "upload failed, status %d %s", st, st < 0 ? "" : u->resp.body);
    return false;
}

static void write_url(void)
{
    char db[3 * sizeof net_cfg->influx_db];
    url_encode(db, sizeof db, net_cfg->influx_db);
    snprintf(url, sizeof url, "%s/api/v3/write_lp?db=%s&precision=millisecond&no_sync=true", net_cfg->influx_url, db);
}

/* a batch handed to the app; it is uploaded by the same rule as over the WLAN */
static bool post_phone(const char *body, size_t len, void *ctx)
{
    (void)ctx;
    int st = -1;
    char answer[96] = "";
    if (ble_up(RELAY_INFLUX, url, body, len, net_phone_go, &st, answer, sizeof answer) &&
        influx_written(st, influx_scan(0, answer, strlen(answer)), answer)) {
        if (st == 400) ESP_LOGW(TAG, "InfluxDB rejected part of a batch (400): %s", answer);
        taken++;
        if (jolt_by_phone()) report_due();              /* a long backlog does not silence jolt */
        return true;
    }
    if (!net_phone_go() || !(ble_relay() & RELAY_INFLUX)) return false;   /* cut off by us, or the app is gone */
    if (st < 0) snprintf(upload_err, sizeof upload_err, "phone: %.32s", answer[0] ? answer : "no answer");
    else set_upload_error(st, answer);
    ESP_LOGW(TAG, "upload through the phone failed, status %d %s", st, answer);
    return false;
}

/* no token from here, the app has its own; no "U" record */
bool run_phone(void)
{
    if (!net_cfg->influx_url[0]) return false;
    write_url();
    if (!storage_pending()) storage_rotate();           /* a card: no new file every minute while the phone has no net */
    uint32_t was = taken;
    int64_t t0 = dev_ms();
    if (!storage_upload(net_cfg, post_phone, NULL)) return false;
    upload_err[0] = 0;
    net_last_ok_ms = dev_ms();
    if (taken != was) ESP_LOGI(TAG, "upload through the phone complete (%u batches in %lld ms)", (unsigned)(taken - was), (long long)(dev_ms() - t0));
    return true;
}

void run_once(bool road)
{
    bool any = false;                                   /* network 1 may be empty while 3 is set */
    for (int k = 0; k < CFG_WIFI_MAX; k++) any = any || net_cfg->wifi_ssid[k][0];
    if (!any || (!net_cfg->influx_url[0] && !jolt_on())) return;
    if (!connect_known(road) || !net_cfg->influx_url[0] || net_stopping) return;
    const char *auth = influx_auth();
    influx_up_t u = { 0 };
    snprintf(url, sizeof url, "%s/health", net_cfg->influx_url);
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
        if (st < 0) { set_upload_error(st, ""); ESP_LOGW(TAG, "server not reachable (%s)", esp_err_to_name(err)); esp_http_client_cleanup(u.h); return; }
        /* 403: the token is known but may not read /health - normal for a token that may only write */
        if (st == 401) ESP_LOGW(TAG, "InfluxDB does not know the token (401) - uploads will fail");
        else ESP_LOGI(TAG, "InfluxDB reachable, token %s (%d)", st == 403 ? "known" : "accepted", st);
    }
    if (last_sync_dev < 0) { snprintf(upload_err, sizeof upload_err, "the server sends no time"); ESP_LOGW(TAG, "server sends no Date header - cannot timestamp"); esp_http_client_cleanup(u.h); return; }
    write_url();
    esp_http_client_set_url(u.h, url);
    esp_http_client_set_method(u.h, HTTP_METHOD_POST);
    esp_http_client_set_header(u.h, "Content-Type", "text/plain; charset=utf-8");
    if (net_stopping) { esp_http_client_cleanup(u.h); return; }   /* the card is about to go */
    storage_rotate();
    int64_t t0 = dev_ms();
    bool ok = storage_upload(net_cfg, post_lp, &u);
    esp_http_client_cleanup(u.h);
    if (ok) {
        upload_err[0] = 0;
        int64_t ms = dev_ms() - t0;
        unsigned heap = (unsigned)(esp_get_minimum_free_heap_size() / 1024);
        ESP_LOGI(TAG, "upload complete (%d batches in %lld ms, heap min %u kB)", u.batches, (long long)ms, heap);
        net_last_ok_ms = dev_ms();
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
