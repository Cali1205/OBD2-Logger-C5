/* Sniffer: listen-only on an OBD Y-cable next to another tester (e.g. OBDeleven). The logger starts as
 * a sniffer once when the app asks for it, the sniffer build (CONFIG_LOGGER_CAN_SNIFF) always.
 *
 * Every frame goes to the card in candump format; notes typed on the phone go to a second file on the
 * same clock. The control panel (sniff.html) runs on the chip's own WLAN "OBD2-Sniff", http://192.168.4.1,
 * and can also open the two files later on a PC.
 *   /sd/SNIFF/Snnnnn.LOG   (12.345678) can0 17FC0076#0322F19055555555
 *   /sd/SNIFF/Snnnnn.TXT   (12.345678) note <text>
 * Times are seconds since power-on; the panel stores the phone's clock as a "#clock" note. */
#include <dirent.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs.h"
#include "esp_heap_caps.h"
#include "can_drv.h"
#include "logger.h"

#define SSID      "OBD2-Sniff"
#define PASS      "obd2sniff"
#define SNIFF_DIR "/sd/SNIFF"
#define RING_MAX  2048            /* frames kept in RAM for the live view (24 bytes each), if the memory is there */
#define RESERVE   (40 * 1024)     /* left free for the access point, HTTP and CAN at run time */
#define NOTES     64
#define NOTE_LEN  160
#define POLL_MAX  400             /* frames per /poll answer; the panel asks again at once when there are more */

static const char *TAG = "sniff";
extern const char html_start[] asm("_binary_sniff_html_start");
extern const char html_end[] asm("_binary_sniff_html_end");

typedef struct { int64_t us; char txt[NOTE_LEN]; } note_t;

/* allocated only in sniffer mode: the logger next to WLAN and Bluetooth cannot spare ~60 kB */
static can_frame_t *ring;
static volatile uint32_t fseq;    /* frames received so far; ring[i % ring_n] holds frame i */
static uint32_t ring_n;
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static note_t *notes;             /* only the HTTP server task touches these */
static uint32_t nseq;
static FILE *flog, *fnote;
static char name[8];              /* "S00001" */
static uint32_t boot_id;
static bool can_ok;
static QueueHandle_t sniff_q;

static int fmt_time(char *b, size_t n, int64_t us)
{
    return snprintf(b, n, "(%" PRId64 ".%06" PRId64 ")", us / 1000000, us % 1000000);
}

static int fmt_frame(char *b, size_t n, const can_frame_t *f)
{
    int k = fmt_time(b, n, f->us);
    k += snprintf(b + k, n - k, " can0 %0*" PRIX32 "#", f->ext ? 8 : 3, f->id);
    for (int i = 0; i < f->len; i++) k += snprintf(b + k, n - k, "%02X", f->d[i]);
    b[k++] = '\n'; b[k] = 0;
    return k;
}

static void sd_open(void)
{
    if (!storage_mount()) { ESP_LOGW(TAG, "no card - live view only"); return; }
    mkdir(SNIFF_DIR, 0775);
    unsigned max = 0;
    DIR *d = opendir(SNIFF_DIR);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) if (e->d_name[0] == 'S' || e->d_name[0] == 's') { unsigned v = strtoul(e->d_name + 1, NULL, 10); if (v > max) max = v; }
        closedir(d);
    }
    snprintf(name, sizeof name, "S%05u", (max + 1) % 100000);
    char p[40];
    snprintf(p, sizeof p, SNIFF_DIR "/%s.LOG", name); flog = fopen(p, "w");
    snprintf(p, sizeof p, SNIFF_DIR "/%s.TXT", name); fnote = fopen(p, "w");
    if (flog) setvbuf(flog, NULL, _IOFBF, 8192);
    ESP_LOGI(TAG, "recording to %s.LOG / .TXT", name);
}

static void add_note(const char *txt)
{
    note_t *n = &notes[nseq % NOTES];
    n->us = esp_timer_get_time();
    snprintf(n->txt, sizeof n->txt, "%s", txt);
    for (char *c = n->txt; *c; c++) if ((unsigned char)*c < 0x20) *c = ' ';
    nseq++;
    if (fnote) {
        char t[32]; fmt_time(t, sizeof t, n->us);
        fprintf(fnote, "%s note %s\n", t, n->txt);
        fflush(fnote); fsync(fileno(fnote));        /* a note is worth more than the frames around it */
    }
}

static void rx_task(void *arg)
{
    QueueHandle_t q = arg;
    can_frame_t f; char line[48];
    int64_t flushed = 0; int busy = -1;
    for (;;) {
        bool got = xQueueReceive(q, &f, pdMS_TO_TICKS(200)) == pdTRUE;
        if (got) {
            portENTER_CRITICAL(&mux);
            ring[fseq % ring_n] = f; fseq++;
            portEXIT_CRITICAL(&mux);
            if (flog) { fmt_frame(line, sizeof line, &f); fputs(line, flog); }
        }
        if (got != busy) { busy = got; if (got) led_rgb(0, 8, 0); else if (flog) led_rgb(0, 0, 4); else led_rgb(8, 0, 0); }
        int64_t now = esp_timer_get_time();
        if (flog && now - flushed > 1000000) { fflush(flog); fsync(fileno(flog)); flushed = now; }  /* unplugging loses at most a second */
    }
}

/* ---- HTTP: the panel, live traffic, notes, files */

static uint32_t query_u32(httpd_req_t *r, const char *key)
{
    char q[96], v[16];
    if (httpd_req_get_url_query_str(r, q, sizeof q) != ESP_OK || httpd_query_key_value(q, key, v, sizeof v) != ESP_OK) return 0;
    return strtoul(v, NULL, 10);
}

static esp_err_t h_page(httpd_req_t *r)
{
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    return httpd_resp_send(r, html_start, html_end - html_start - 1);    /* TEXT embedding appends a NUL */
}

/* "#S key=value ..." then notes and frames after the client's counters, merged by time, candump syntax. */
static esp_err_t h_poll(httpd_req_t *r)
{
    uint32_t f = query_u32(r, "f"), n = query_u32(r, "n");
    uint32_t end = fseq, lost = 0;
    uint32_t oldest = end > ring_n ? end - ring_n : 0;
    if (f > end) f = oldest;                       /* counters from before a restart */
    if (f < oldest) { lost = oldest - f; f = oldest; }
    uint32_t stop = end - f > POLL_MAX ? f + POLL_MAX : end;
    if (n > nseq) n = 0;
    if (nseq - n > NOTES) n = nseq - NOTES;

    can_diag_t d; candrv_diag(&d);
    char b[2048]; int k;
    k = snprintf(b, sizeof b, "#S boot=%" PRIu32 " f=%" PRIu32 " n=%" PRIu32 " lost=%" PRIu32 " more=%d can=%d rx=%" PRIu32
                 " tec=%u rec=%u buserr=%" PRIu32 " state=%d vbat=%.2f file=%s up=%" PRId64 "\n",
                 boot_id, stop, nseq, lost, stop != end, can_ok, d.rx_total, d.tec, d.rec, d.bus_err, d.state,
                 vbat_read(), name[0] ? name : "-", esp_timer_get_time() / 1000);
    httpd_resp_set_type(r, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    while (f < stop || n < nseq) {
        can_frame_t fr = { 0 };
        if (f < stop) { portENTER_CRITICAL(&mux); fr = ring[f % ring_n]; portEXIT_CRITICAL(&mux); }
        bool take_note = n < nseq && (f >= stop || notes[n % NOTES].us <= fr.us);
        if (take_note) {
            k += fmt_time(b + k, sizeof b - k, notes[n % NOTES].us);
            k += snprintf(b + k, sizeof b - k, " note %s\n", notes[n % NOTES].txt);
            n++;
        } else {
            k += fmt_frame(b + k, sizeof b - k, &fr);
            f++;
        }
        if (k > (int)sizeof b - NOTE_LEN - 40) { if (httpd_resp_send_chunk(r, b, k) != ESP_OK) return ESP_FAIL; k = 0; }
    }
    if (k) httpd_resp_send_chunk(r, b, k);
    return httpd_resp_send_chunk(r, NULL, 0);
}

static esp_err_t h_note(httpd_req_t *r)
{
    char t[NOTE_LEN];
    int len = httpd_req_recv(r, t, sizeof t - 1);
    if (len <= 0) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "empty");
    t[len] = 0;
    add_note(t);
    return httpd_resp_sendstr(r, "ok");
}

static esp_err_t h_files(httpd_req_t *r)
{
    httpd_resp_set_type(r, "text/plain");
    DIR *d = opendir(SNIFF_DIR);
    if (!d) return httpd_resp_sendstr(r, "");
    struct dirent *e; char line[64], p[300]; struct stat st;
    while ((e = readdir(d))) {
        snprintf(p, sizeof p, SNIFF_DIR "/%s", e->d_name);
        if (stat(p, &st) == 0) { snprintf(line, sizeof line, "%.12s %ld\n", e->d_name, (long)st.st_size); httpd_resp_sendstr_chunk(r, line); }
    }
    closedir(d);
    return httpd_resp_sendstr_chunk(r, NULL);
}

static esp_err_t h_dl(httpd_req_t *r)
{
    char q[64], f[16];
    if (httpd_req_get_url_query_str(r, q, sizeof q) != ESP_OK || httpd_query_key_value(q, "f", f, sizeof f) != ESP_OK)
        return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "f=");
    for (char *c = f; *c; c++)                                    /* 8.3 names only: nothing outside the folder */
        if (!((*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '.'))
            return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "name");
    char p[40]; snprintf(p, sizeof p, SNIFF_DIR "/%s", f);
    FILE *in = fopen(p, "r");
    if (!in) return httpd_resp_send_err(r, HTTPD_404_NOT_FOUND, "no such file");
    char cd[64]; snprintf(cd, sizeof cd, "attachment; filename=\"%s\"", f);
    httpd_resp_set_type(r, "text/plain");
    httpd_resp_set_hdr(r, "Content-Disposition", cd);
    char buf[2048];                                               /* the server task has an 8 kB stack */
    size_t got;
    while ((got = fread(buf, 1, sizeof buf, in)) > 0)
        if (httpd_resp_send_chunk(r, buf, got) != ESP_OK) { fclose(in); return ESP_FAIL; }
    fclose(in);
    return httpd_resp_send_chunk(r, NULL, 0);
}

/* The only request the sniffer ever sends, on demand: the charge level from the BMS (the first, required
 * query of the jolt profile), to prove wiring and bus work. Listen-only is left for this exchange only. */
/* Why a query failed, in words; NULL when it was answered. */
static const char *why(int res, const char *unit)
{
    static char w[96];
    if (res == Q_OK) return NULL;
    if (res == Q_NEGATIVE) snprintf(w, sizeof w, "%s answers but rejects the request", unit);
    else if (res == Q_TX_FAILED) snprintf(w, sizeof w, "request not acknowledged: wiring, CAN-H/L swapped or bus off");
    else snprintf(w, sizeof w, "no answer from %s (ignition on?)", unit);
    return w;
}

/* OCU answer to 22 24 30 (jolt meb.js, OCU): DMS text such as 48°46'33.6"N, NUL-padded, ISO-8859-1. */
static void gps_text(const uint8_t *pl, size_t pn, char *out, size_t cap)
{
    size_t o = 0;
    bool gap = false;
    for (size_t i = 0; i < pn && o + 3 < cap; i++) {
        uint8_t c = pl[i];
        if (c == 0xB0) { out[o++] = (char)0xC2; out[o++] = (char)0xB0; gap = false; }   /* ° as UTF-8 */
        else if (c > 0x20 && c < 0x7F) { if (gap && o) out[o++] = ' '; out[o++] = (char)c; gap = false; }
        else gap = true;
    }
    out[o] = 0;
}

/* The one active test: HV charge level from the BMS and the car's GPS position from the OCU. */
static esp_err_t h_soc(httpd_req_t *r)
{
    static const pf_addr_t ocu = { "OCU", 0x17FC00BAu, 0x17FE00BAu, true };
    static const uint8_t gps_req[3] = { 0x22, 0x24, 0x30 };
    const pf_profile_t *p = &profile_meb;
    const pf_query_t *q = p->queries;
    while (!q->required) q++;
    cfg_t c; cfg_defaults(&c);
    candrv_stop();
    candrv_listen_only = false;
    const uint8_t *pl; size_t pn; double raw;
    char out[240], pos[64];
    bool up = can_start();
    int res = up ? can_query(&p->addrs[q->addr], q->req, (uint8_t)c.can_pad, &pl, &pn) : Q_TX_FAILED;
    int o;
    if (res == Q_OK && pf_decode(&q->vals[0], pl, pn, &raw)) {
        double bms = meb_soc_bms(raw);
        o = snprintf(out, sizeof out, "SoC %.1f %% (BMS gross %.1f %%)", meb_soc_hmi(bms), bms);
    }
    else if (res == Q_OK) o = snprintf(out, sizeof out, "BMS answer not readable");
    else o = snprintf(out, sizeof out, "%s", why(res, "BMS"));
    if (res != Q_TX_FAILED) {                    /* no ACK at all: the second question would only repeat that */
        int g = up ? can_query(&ocu, gps_req, (uint8_t)c.can_pad, &pl, &pn) : Q_TX_FAILED;
        if (g == Q_OK) gps_text(pl, pn, pos, sizeof pos);
        snprintf(out + o, sizeof out - o, " · GPS: %s", g != Q_OK ? why(g, "OCU") : pos[0] ? pos : "empty (no fix?)");
    }
    can_stop();
    candrv_listen_only = true;
    can_ok = candrv_start(sniff_q);
    char n[NOTE_LEN];
    snprintf(n, sizeof n, "Test: %.150s", out);
    add_note(n);
    return httpd_resp_sendstr(r, out);
}

/* back to the logger: the flag was cleared at this start, so a restart is enough */
static esp_err_t h_stop(httpd_req_t *r)
{
    httpd_resp_sendstr(r, "restarting as the logger");
    add_note("back to the logger");
    vTaskDelay(pdMS_TO_TICKS(1200));               /* rx_task syncs the frame file once a second */
    esp_restart();
}

static void ap_start(bool can_exit)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_ap();
    wifi_init_config_t wi = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wi));
    wifi_config_t ap = { .ap = { .ssid = SSID, .ssid_len = sizeof SSID - 1, .password = PASS, .channel = 6,
                                 .max_connection = 3, .authmode = WIFI_AUTH_WPA2_PSK,
#ifdef CONFIG_ESP_WIFI_BSS_MAX_IDLE_SUPPORT
                                 .bss_max_idle_cfg = { .period = WIFI_AP_DEFAULT_MAX_IDLE_PERIOD, .protected_keep_alive = 1 },
#endif
                                 .gtk_rekey_interval = 3600 } };
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    ESP_ERROR_CHECK(esp_wifi_start());

    httpd_handle_t h; httpd_config_t c = HTTPD_DEFAULT_CONFIG();
    c.stack_size = 8192;
    c.lru_purge_enable = true;
    ESP_ERROR_CHECK(httpd_start(&h, &c));
    const httpd_uri_t uris[] = {
        { .uri = "/",      .method = HTTP_GET,  .handler = h_page },
        { .uri = "/poll",  .method = HTTP_GET,  .handler = h_poll },
        { .uri = "/note",  .method = HTTP_POST, .handler = h_note },
        { .uri = "/files", .method = HTTP_GET,  .handler = h_files },
        { .uri = "/dl",    .method = HTTP_GET,  .handler = h_dl },
        { .uri = "/soc",   .method = HTTP_POST, .handler = h_soc },
    };
    for (size_t i = 0; i < sizeof uris / sizeof uris[0]; i++) httpd_register_uri_handler(h, &uris[i]);
    static const httpd_uri_t stop = { .uri = "/stop", .method = HTTP_POST, .handler = h_stop };
    if (can_exit) httpd_register_uri_handler(h, &stop);   /* the sniffer build has no logger to go back to */
}

static bool flag_write(uint8_t v)
{
    nvs_handle_t h;
    if (nvs_open("logger", NVS_READWRITE, &h) != ESP_OK) return false;
    bool ok = nvs_set_u8(h, "sniff", v) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

bool sniff_request(void) { return flag_write(1); }

bool sniff_requested(void)
{
    nvs_handle_t h; uint8_t v = 0;
    if (nvs_open("logger", NVS_READONLY, &h) == ESP_OK) { nvs_get_u8(h, "sniff", &v); nvs_close(h); }
    /* cleared before the sniffer runs: a crash, a reset or unplugging always ends in the logger */
    return v && flag_write(0);
}

void sniff_main(double v_off)
{
    boot_id = esp_random();
    notes = calloc(NOTES, sizeof *notes);
    QueueHandle_t q = sniff_q = xQueueCreate(512, sizeof(can_frame_t));
    if (!notes || !q) { ESP_LOGE(TAG, "no memory for the sniffer"); esp_restart(); }
    sd_open();
    ap_start(v_off > 0);
    /* The access point first, the live ring from what is left: inside the logger firmware its own buffers
     * take ~95 kB, and a ring of the full size would starve the access point. The card keeps every frame. */
    size_t room = esp_get_free_heap_size(), big = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
    room = room > RESERVE ? room - RESERVE : 0;
    ring_n = (room < big ? room : big) / sizeof *ring;
    if (ring_n > RING_MAX) ring_n = RING_MAX;
    ring = ring_n >= 128 ? calloc(ring_n, sizeof *ring) : NULL;
    if (!ring) { ESP_LOGE(TAG, "no memory for the sniffer"); esp_restart(); }
    ESP_LOGI(TAG, "live ring %u frames, %u bytes free", (unsigned)ring_n, (unsigned)esp_get_free_heap_size());
    candrv_listen_only = true;
    can_ok = candrv_start(q);
    if (!can_ok) ESP_LOGE(TAG, "CAN did not start");
    xTaskCreate(rx_task, "sniff", 4096, q, 10, NULL);
    ESP_LOGW(TAG, "sniffer: WLAN %s / %s, http://192.168.4.1", SSID, PASS);
    /* The sniffer never sleeps. Left in a parked car it would drain the 12 V battery, so once the car is
     * asleep it hands over to the logger, which does sleep. On USB (below 6 V) there is nothing to protect. */
    int low_s = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(10000));
        double v = vbat_read();
        low_s = v_off > 0 && v >= 6.0 && v < v_off ? low_s + 10 : 0;
        if (low_s >= 600) {
            ESP_LOGW(TAG, "%.2f V for 10 minutes - the car is asleep, back to the logger", v);
            vTaskDelay(pdMS_TO_TICKS(1200));
            esp_restart();
        }
    }
}
