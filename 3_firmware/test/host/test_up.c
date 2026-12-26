/* A request handed to the phone (ble_tx.c) against a simulated Bluetooth link and app: what the app puts together
 * from the notifications is the body, "live" lines of the main loop in between do no harm, and only the answer to
 * this very request counts. */
#include <stdarg.h>
#include <string.h>
#include "idf.h"
#define strlcpy(d, s, n) ((void)snprintf(d, n, "%s", s))
esp_err_t nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *v);
esp_err_t nvs_set_u8(nvs_handle_t h, const char *k, uint8_t v);
unsigned esp_get_free_heap_size(void);
typedef void *TaskHandle_t;
#include "../../main/ble_tx.c"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

ble_link_t ble_link = { .conn = 1, .subscribed = true, .running = true };
static int64_t now;
static bool ota, locked, mute, secured = true;
static int cut_at, lines_live, held_ms, worst_held_ms;
/* the app */
static char rx[400], body[9000], url[400], said_id[12], reply[200];
static size_t nrx, nbody;
static int ends, live_seen;

static void app_line(const char *l)
{
    if (!strncmp(l, "up ", 3)) { nbody = 0; sscanf(l, "up %11s %*s %399s", said_id, url); }
    else if (*l == '+') { size_t n = strlen(l + 1); memcpy(body + nbody, l + 1, n); body[nbody + n] = '\n'; nbody += n + 1; }
    else if (!strncmp(l, "live", 4)) live_seen++;
    else if (!strncmp(l, "up-end ", 7)) {
        char id[12]; unsigned bytes;
        ends++;
        if (sscanf(l, "up-end %11s %u", id, &bytes) != 2 || strcmp(id, said_id)) return;
        char a[220];
        ble_up_answer("999 204");                                       /* a late one to something older */
        if (mute) return;
        snprintf(a, sizeof a, "%s %s", id, bytes == nbody ? reply : "-2 incomplete");
        ble_up_answer(a);
    }
}
static char acc[3000]; static size_t nacc;
struct os_mbuf { int unused; };
struct os_mbuf *ble_hs_mbuf_from_flat(const void *p, uint16_t n) { memcpy(rx, p, n); nrx = n; static struct os_mbuf m; return &m; }
int ble_gatts_notify_custom(uint16_t c, uint16_t h, struct os_mbuf *om)
{
    (void)c; (void)h; (void)om;
    CHECK(locked, "sent without the lock");
    static int count;
    if (cut_at && ++count == cut_at) { count = cut_at = 0; return 7; }
    now += 30; held_ms += 30;
    for (size_t i = 0; i < nrx; i++) {
        if (rx[i] != '\n') { acc[nacc++] = rx[i]; continue; }
        acc[nacc] = 0; nacc = 0;
        app_line(acc);
    }
    return 0;
}
uint16_t ble_att_mtu(uint16_t c) { (void)c; return 185; }
int os_msys_num_free(void) { return 20; }
int ble_gap_conn_find(uint16_t c, struct ble_gap_conn_desc *d) { (void)c; d->sec_state.encrypted = d->sec_state.authenticated = secured; return 0; }

SemaphoreHandle_t xSemaphoreCreateMutex(void) { return (void *)1; }
void xSemaphoreTake(SemaphoreHandle_t m, int64_t t) { (void)m; (void)t; CHECK(!locked, "taken twice"); locked = true; held_ms = 0; }
void xSemaphoreGive(SemaphoreHandle_t m) { (void)m; locked = false; if (held_ms > worst_held_ms) worst_held_ms = held_ms; }
static char slot[UP_ANSWER]; static bool full;
QueueHandle_t xQueueCreate(int n, size_t item) { CHECK(n == 1 && item == sizeof slot, "queue"); return (void *)1; }
void xQueueOverwrite(QueueHandle_t q, const void *p) { (void)q; memcpy(slot, p, sizeof slot); full = true; }
int xQueueReceive(QueueHandle_t q, void *p, int64_t ms) { (void)q; if (!full) { now += ms; return 0; } full = false; memcpy(p, slot, sizeof slot); return pdTRUE; }
void vTaskDelay(int64_t ms)                 /* the main loop gets its turn when the lock is free */
{
    now += ms;
    if (!locked && lines_live) { lines_live--; ble_send_round("S 5000 soc_raw=180,speed_kmh=50"); }
}
int64_t dev_ms(void) { return now; }
int64_t esp_timer_get_time(void) { return now * 1000; }
bool ota_running(void) { return ota; }
bool ble_sniff_wanted(void) { return false; }
bool ble_reboot_pending(void) { return false; }
void ble_v2x_tx_active(bool on) { static bool was; CHECK(on != was, "the radio's hold is balanced"); was = on; }
void sim_log(const char *fmt, ...) { (void)fmt; }
/* not needed for a request */
esp_reset_reason_t esp_reset_reason(void) { return ESP_RST_POWERON; }
const esp_app_desc_t *esp_app_get_description(void) { static const esp_app_desc_t d = { "1.0" }; return &d; }
unsigned esp_get_free_heap_size(void) { return 0; }
void net_status(char *s, size_t n, int64_t *a, int64_t *b) { (void)n; *s = 0; *a = *b = -1; }
const char *net_problem(void) { return ""; }
const char *net_upload_error(void) { return ""; }
bool storage_pending(void) { return true; }
bool storage_has_card(void) { return false; }
bool storage_durable(void) { return true; }
int storage_fill_pct(void) { return 1; }
uint32_t storage_lost(void) { return 0; }
esp_err_t nvs_open(const char *a, int m, nvs_handle_t *h) { (void)a; (void)m; (void)h; return ESP_ERR_NVS_NOT_FOUND; }
void nvs_close(nvs_handle_t h) { (void)h; }
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return 0; }
esp_err_t nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *v) { (void)h; (void)k; (void)v; return 1; }
esp_err_t nvs_set_u8(nvs_handle_t h, const char *k, uint8_t v) { (void)h; (void)k; (void)v; return 1; }
esp_err_t nvs_get_str(nvs_handle_t h, const char *k, char *v, size_t *n) { (void)h; (void)k; (void)v; (void)n; return 1; }
esp_err_t nvs_set_str(nvs_handle_t h, const char *k, const char *v) { (void)h; (void)k; (void)v; return 1; }

static int64_t stop_at = INT64_MAX;
static bool go(void) { return now < stop_at; }
static int st; static char answer[96];
static bool up(const char *b, size_t n) { st = 0; answer[0] = 0; return ble_up(RELAY_INFLUX, "https://influx.example.org/api/v3/write_lp?db=car", b, n, go, &st, answer, sizeof answer); }

int main(void)
{
    ble_tx_setup();
    static cfg_t c; cfg_defaults(&c); ble_link.active = &c;
    /* a full batch: short lines, one of just the buffer's size and one beyond it */
    static char b[6000]; size_t n = 0;
    static const int len[] = { 40, 1021, 1022, 1023, 1500, 7, 300 };
    for (size_t i = 0; i < sizeof len / sizeof len[0]; i++) { for (int k = 0; k < len[i]; k++) b[n++] = (char)('a' + (k + (int)i) % 26); b[n++] = '\n'; }

    strcpy(reply, "204");
    ble_link.relay = RELAY_INFLUX;
    CHECK(!ble_relay() && !up(b, n) && !ends, "not before the car is read");
    ble_state("active", 0);
    CHECK(ble_relay() == RELAY_INFLUX, "offered");
    CHECK(up(b, n) && st == 204 && nbody == n && !memcmp(body, b, n), "the body arrives whole: %u of %u bytes, status %d", (unsigned)nbody, (unsigned)n, st);
    CHECK(!strcmp(url, "https://influx.example.org/api/v3/write_lp?db=car"), "url %s", url);
    lines_live = 5; live_seen = 0; worst_held_ms = 0;
    CHECK(up(b, n) && st == 204 && live_seen == 5 && !memcmp(body, b, n), "with the main loop's lines in between: %d", live_seen);
    CHECK(worst_held_ms <= 30 * 10, "the lock is held for one line only: %d ms", worst_held_ms);
    strcpy(reply, "400 {\"error\":\"partial write of line protocol occurred\"}");
    CHECK(up(b, n) && st == 400 && influx_written(st, influx_scan(0, answer, strlen(answer)), answer), "the server's words arrive: %s", answer);
    CHECK(up("{\"token\":\"\"}", 12) && nbody == 13, "a body without a line break");
    strcpy(reply, "204");
    cut_at = 9;
    CHECK(up(b, n) && st == -2 && !strcmp(answer, "incomplete"), "a lost notification is noticed: %d %s", st, answer);
    int64_t t0 = now;
    mute = true;
    CHECK(!up(b, n) && now - t0 >= 20000 && now - t0 < 24000, "no answer: given up after %lld ms", (long long)(now - t0));
    stop_at = now + 5000;
    CHECK(!up(b, n) && now - stop_at <= 400, "wanted elsewhere: %lld ms later", (long long)(now - stop_at));
    stop_at = INT64_MAX; mute = false;
    ble_link.relay = RELAY_JOLT; ends = 0;
    CHECK(!up(b, n) && !ends, "not offered for this server");
    ble_link.relay = RELAY_INFLUX;
    ota = true; CHECK(!ble_relay(), "not during an update"); ota = false;
    secured = false; CHECK(!ble_relay(), "only over a paired link"); secured = true;
    ble_state("quiet", 0); CHECK(!ble_relay(), "not once the car is off");
    printf("up: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
