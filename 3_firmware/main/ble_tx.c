/* What goes to the app: lines and the sniffer stream on TX, the status, the kept summaries. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "ble_priv.h"

static const char *TAG = "ble";

static SemaphoreHandle_t tx_mtx;
static char state_name[16] = "boot";
static double vbat_last;
static uint32_t rounds;
static char last_round[REC_MAX + 8];   /* "live ...\n", sent again on connect, so the app shows values at once; tx_mtx */
static char txbuf[1024];               /* any other message on its way out; tx_mtx. The longest is the status: 821 bytes at most */
static int64_t trip_ms = -1, charge_ms = -1;     /* start of the running trip/charge, -1: none */
#define UP_ANSWER 120                  /* "<id> <status> <90 bytes of the server's answer>" */
static QueueHandle_t up_q;             /* the app's latest one, as it came */

size_t ble_chunk(uint16_t c)
{
    size_t mtu = ble_att_mtu(c);
    return mtu > 23 ? mtu - 3 : 20;
}

/* encrypted and authenticated: nothing goes to anyone else. A restored bond brings "authenticated" with it. */
bool ble_secured(uint16_t c)
{
    struct ble_gap_conn_desc d;
    return ble_gap_conn_find(c, &d) == 0 && d.sec_state.encrypted && d.sec_state.authenticated;
}

/* keep: buffers left for everything but the sniffer stream, so the app's commands still get through */
static void tx_raw(const char *p, size_t n, int keep)
{
    if (ble_link.conn == BLE_HS_CONN_HANDLE_NONE || !ble_link.subscribed || !ble_secured(ble_link.conn)) return;
    size_t chunk = ble_chunk(ble_link.conn);
    while (n) {
        size_t k = n < chunk ? n : chunk;
        int rc = BLE_HS_ENOMEM;
        /* the sniffer stream waits longer instead of losing frames: its own queue counts what overflows */
        int waited = 0, limit = keep ? 1000 : 100;
        for (int tries = 0; tries < limit && ble_link.conn != BLE_HS_CONN_HANDLE_NONE; tries++) {
            if (os_msys_num_free() <= keep && waited++ < 400) { vTaskDelay(pdMS_TO_TICKS(5)); tries--; continue; }
            struct os_mbuf *om = ble_hs_mbuf_from_flat(p, k);
            rc = om ? ble_gatts_notify_custom(ble_link.conn, ble_link.tx_handle, om) : BLE_HS_ENOMEM;   /* consumes om */
            if (rc != BLE_HS_ENOMEM && rc != BLE_HS_EBUSY) break;
            vTaskDelay(pdMS_TO_TICKS(10));                  /* controller buffers full: let them drain */
        }
        if (rc) { ESP_LOGW(TAG, "notify failed (%d), message cut", rc); return; }
        p += k; n -= k;
    }
}

/* a whole message with its '\n'; tx_mtx held */
static void tx_msg(const char *p, size_t n)
{
    ble_v2x_tx_active(true);
    tx_raw(p, n, 0);
    ble_v2x_tx_active(false);
}

/* txbuf holds a message of n bytes; tx_mtx held */
static void tx_send(int n)
{
    if (n <= 0) return;
    if ((size_t)n > sizeof txbuf - 2) n = sizeof txbuf - 2;
    txbuf[n++] = '\n';
    tx_msg(txbuf, (size_t)n);
}

void ble_say(const char *fmt, ...)
{
    if (!ble_link.subscribed) return;
    va_list ap;
    va_start(ap, fmt);
    xSemaphoreTake(tx_mtx, portMAX_DELAY);
    tx_send(vsnprintf(txbuf, sizeof txbuf - 1, fmt, ap));
    xSemaphoreGive(tx_mtx);
    va_end(ap);
}

static const char *reset_name(void)
{
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "power-on";
    case ESP_RST_DEEPSLEEP: return "sleep";
    case ESP_RST_PANIC: case ESP_RST_CPU_LOCKUP: return "crash";
    case ESP_RST_BROWNOUT: case ESP_RST_PWR_GLITCH: return "brownout";
    case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: return "watchdog";
    default: return "restart";
    }
}

void ble_send_status(void)
{
    if (!ble_link.subscribed) return;
    char ssid[33];
    int64_t up_ms, jolt_ms;
    net_status(ssid, sizeof ssid, &up_ms, &jolt_ms);
    int64_t now = dev_ms();
    logger_status_t s = {
        .state = state_name, .vbat = vbat_last, .pending = storage_pending(), .ssid = ssid,
        .upload_s = up_ms < 0 ? -1 : (now - up_ms) / 1000, .jolt_s = jolt_ms < 0 ? -1 : (now - jolt_ms) / 1000,
        .uptime_s = now / 1000, .rounds = rounds, .fw = esp_app_get_description()->version,
        .heap = esp_get_free_heap_size(), .pairing = esp_timer_get_time() < ble_link.pair_until_us, .vehicle = ble_link.active->vehicle,
        .card = storage_has_card(), .trip_s = trip_ms < 0 ? -1 : (now - trip_ms) / 1000,
        .charge_s = charge_ms < 0 ? -1 : (now - charge_ms) / 1000, .wifi_err = net_problem(),
        .store = storage_has_card() ? "card" : storage_durable() ? "flash" : "ram",
        .buf_pct = storage_has_card() || !storage_durable() ? -1 : storage_fill_pct(), .lost = storage_lost(),
        .upload_err = net_upload_error(), .reset = reset_name() };
    xSemaphoreTake(tx_mtx, portMAX_DELAY);
    memcpy(txbuf, "status ", 7);
    size_t n = status_json(txbuf + 7, sizeof txbuf - 8, &s);
    if (n) tx_send((int)n + 7);
    xSemaphoreGive(tx_mtx);
}

/* ------------------------------------------------------------------ kept summaries */

/* The last trips and charges stay in NVS, so the app gets them on its next connect even without a
 * card and with the phone out of range when they ended. Slot "sN" holds "<epoch> T|C <start_ms> <fields>". */
#define KEPT 8

void ble_keep(uint32_t epoch, const char *stored)
{
    nvs_handle_t h; uint8_t next = 0; char key[4];
    if (nvs_open("sums", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_get_u8(h, "next", &next);
    snprintf(key, sizeof key, "s%u", (unsigned)(next % KEPT));
    size_t cap = strlen(stored) + 8;
    char *v = malloc(cap);
    if (v) {
        kept_format(v, cap, epoch, stored);
        if (nvs_set_str(h, key, v) == ESP_OK) nvs_set_u8(h, "next", (uint8_t)((next + 1) % KEPT));
        nvs_commit(h);
        free(v);
    }
    nvs_close(h);
}

/* oldest first; "ago_s" tells the app when it began, which only this power-on's clock can say */
void ble_replay_summaries(void)
{
    static char v[640];
    nvs_handle_t h; uint8_t next = 0; char key[4];
    if (nvs_open("sums", NVS_READONLY, &h) != ESP_OK) return;
    nvs_get_u8(h, "next", &next);
    for (unsigned i = 0; i < KEPT; i++) {
        size_t len = sizeof v;
        snprintf(key, sizeof key, "s%u", (next + i) % KEPT);
        const char *word, *body; int64_t ago;
        if (nvs_get_str(h, key, v, &len) != ESP_OK || !kept_parse(v, len, ble_link.boot_epoch, dev_ms(), &word, &body, &ago)) continue;
        if (ago >= 0) ble_say("%s %s,ago_s=%lld", word, body, (long long)ago);
        else ble_say("%s %s", word, body);
    }
    nvs_close(h);
}

void ble_stream(const char *p, size_t n)
{
    if (!ble_link.subscribed) return;
    xSemaphoreTake(tx_mtx, portMAX_DELAY);
    tx_raw(p, n, 10);
    xSemaphoreGive(tx_mtx);
}

size_t ble_stream_chunk(void)
{
    uint16_t c = ble_link.conn;
    return c != BLE_HS_CONN_HANDLE_NONE ? ble_chunk(c) : 20;
}

void ble_state_name(char *out, size_t cap) { strlcpy(out, state_name, cap); }

bool ble_car_read(void) { return !strcmp(state_name, "active") || !strcmp(state_name, "usb"); }

void ble_state(const char *state, double vbat)
{
    vbat_last = vbat;
    bool changed = strcmp(state, state_name) != 0;
    strlcpy(state_name, state, sizeof state_name);
    if (changed && ble_link.running) ble_send_status();
}

void ble_session(int64_t trip_start_ms, int64_t charge_start_ms)
{
    bool changed = trip_start_ms != trip_ms || charge_start_ms != charge_ms;
    trip_ms = trip_start_ms; charge_ms = charge_start_ms;
    if (changed && ble_link.running) ble_send_status();
}

/* the last round once more, or stored as the new one */
static void send_live(const char *stored)
{
    xSemaphoreTake(tx_mtx, portMAX_DELAY);
    if (stored) snprintf(last_round, sizeof last_round, "live %s\n", stored + 2);
    if (last_round[0] && ble_link.subscribed) tx_msg(last_round, strlen(last_round));
    xSemaphoreGive(tx_mtx);
}

void ble_send_last_round(void) { send_live(NULL); }

void ble_send_round(const char *stored)
{
    if (!stored[0] || stored[1] != ' ') return;
    if (stored[0] == 'S') {
        if (!ble_link.running) return;
        rounds++;
        send_live(stored);
        ble_send_status();
    } else if (stored[0] == 'T' || stored[0] == 'C') {
        ble_keep(ble_link.boot_epoch, stored);
        if (ble_link.running) ble_say("%s %s", stored[0] == 'T' ? "trip" : "charge", stored + 2);
    }
}

/* ------------------------------------------------------------------ requests the app sends for the logger */

int ble_relay(void)
{
    if (!ble_link.subscribed || !ble_secured(ble_link.conn) || !ble_car_read() || ota_running() || ble_sniff_wanted() ||
        ble_reboot_pending()) return 0;
    return ble_link.relay;
}

/* one line of a body, "+" before it and "\n" after it; a batch line can be longer than txbuf */
static void tx_body_line(const char *p, size_t n)
{
    xSemaphoreTake(tx_mtx, portMAX_DELAY);
    size_t k = n < sizeof txbuf - 2 ? n : sizeof txbuf - 2;
    txbuf[0] = '+';
    memcpy(txbuf + 1, p, k);
    if (k == n) { txbuf[k + 1] = '\n'; tx_msg(txbuf, k + 2); }
    else {
        ble_v2x_tx_active(true);
        tx_raw(txbuf, k + 1, 0);
        tx_raw(p + k, n - k, 0);
        tx_raw("\n", 1, 0);
        ble_v2x_tx_active(false);
    }
    xSemaphoreGive(tx_mtx);
}

static bool up_go(int server, bool (*go)(void)) { return go() && (ble_relay() & server); }

bool ble_up(int server, const char *url, const char *body, size_t len, bool (*go)(void), int *status, char *answer, size_t cap)
{
    static uint32_t id;                                        /* only the net task asks */
    if (!up_go(server, go)) return false;
    ble_say("up %u %s %s", (unsigned)++id, server == RELAY_JOLT ? "jolt" : "influx", url);
    const char *line;
    for (size_t n, pos = 0; up_next(body, len, &pos, &line, &n);) {
        vTaskDelay(1);      /* a mutex is not handed over fairly: in this gap the main loop's "live" gets it */
        if (!up_go(server, go)) return false;
        tx_body_line(line, n);                                 /* a cut line shows in the byte count */
    }
    vTaskDelay(1);
    if (!up_go(server, go)) return false;
    ble_say("up-end %u %u", (unsigned)id, (unsigned)up_bytes(body, len));
    char a[UP_ANSWER];
    for (int64_t t0 = dev_ms(); up_go(server, go) && dev_ms() - t0 < 20000;)
        if (xQueueReceive(up_q, a, pdMS_TO_TICKS(100)) == pdTRUE && up_reply(a, id, status, answer, cap)) return true;
    return false;
}

void ble_up_answer(const char *arg)                            /* the blecmd task */
{
    char a[UP_ANSWER];
    strlcpy(a, arg, sizeof a);
    xQueueOverwrite(up_q, a);                                  /* status and text travel together */
}

void ble_tx_setup(void)
{
    if (!tx_mtx) tx_mtx = xSemaphoreCreateMutex();
    if (!up_q) up_q = xQueueCreate(1, UP_ANSWER);
}
