/* Car2X (CONFIG_LOGGER_V2X, switched at runtime by car2x=0/1): the radio listens on the ITS-G5 control channel (5900 MHz, 802.11p)
 * while the car moves and hands itself to the WLAN for an upload when the car stands.
 *  - capture build only (CONFIG_LOGGER_V2X_CAPTURE): every ITS-G5 frame goes into the unused firmware slot as a pcap (radiotap with RSSI), kept across
 *    power-ons until the slot is full; read it with tools/v2x_dump.py
 *  - the own car's CAMs become V lines (table cam)
 *  - counters go into each round's S line (v2x_*), so a drive without a laptop still tells how it went
 * Receive only: nothing is ever sent on 5.9 GHz. phy_11p_set/phy_change_channel are undocumented
 * functions of the PHY library (as used by github.com/pit711/V2X2MAP). */
#include "sdkconfig.h"
#ifdef CONFIG_LOGGER_V2X
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "logger.h"
#include "v2x.h"

void phy_11p_set(int enable, int unknown);
void phy_change_channel(int mhz, int a, int b, int c);

static const char *TAG = "v2x";
#define V2X_MHZ 5900                  /* G5CC, the control channel CAMs go out on */
#define MAX_FRAME 1600

typedef struct { int64_t dev_ms; int8_t rssi; uint16_t len; uint8_t b[]; } rx_t;

static QueueHandle_t q;
static SemaphoreHandle_t radio_mtx;
static TaskHandle_t coex_h;
static volatile bool wanted;
static bool phy_on, logged_start;
#ifdef CONFIG_LOGGER_V2X_CAPTURE
static const esp_partition_t *cap;    /* the firmware slot not running */
static uint32_t cap_off, cap_erased;  /* write position, end of the erased part */
static bool cap_full;
#endif

/* counters since the last round's fields; the car as OBD last saw it */
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static uint32_t n_frames, n_ego, n_drop, n_cam_lines, n_ble_lost;
static int32_t rssi_ego_sum;
static int64_t rx_since_us, rx_on_us, rx_t0_us;
static double car_lat = NAN, car_lon = NAN, car_kmh = NAN;
static int64_t last_win_ms = -1; static int last_win_ok = -1;
static int64_t win_t0 = -1, win_before;          /* WLAN window open since (dev ms), -1: closed */
static bool win_was;
static v2x_ego_t ego;

#ifdef CONFIG_LOGGER_V2X_CAPTURE
/* ---------------------------------------------------------------- capture into the free firmware slot */
static void cap_open(void)
{
    cap = esp_ota_get_next_update_partition(NULL);
    if (!cap) { ESP_LOGW(TAG, "no free firmware slot: no capture"); return; }
    uint32_t magic = 0;
    esp_partition_read(cap, 0, &magic, 4);
    if (magic != 0xa1b2c3d4u) {
        /* pcap, version 2.4, snaplen 65535, linktype 127 (radiotap) */
        static const uint32_t hdr[6] = { 0xa1b2c3d4u, 0x00040002u, 0, 0, 65535, 127 };
        esp_partition_erase_range(cap, 0, 4096);
        esp_partition_write(cap, 0, hdr, sizeof hdr);
        cap_off = 24; cap_erased = 4096;
    } else {
        /* carry on behind the last record: an erased length ends the list */
        uint32_t o = 24, h[4];
        while (o + 16 <= cap->size && esp_partition_read(cap, o, h, 16) == ESP_OK && h[2] != 0xFFFFFFFFu && h[2] <= MAX_FRAME + 16)
            o += 16 + h[2];
        cap_off = o; cap_erased = (o + 4095) & ~4095u;
    }
    ESP_LOGI(TAG, "capture in %s at %u of %u kB", cap->label, (unsigned)(cap_off / 1024), (unsigned)(cap->size / 1024));
}

static void cap_put(const rx_t *r)
{
    if (!cap || cap_full || ota_running()) return;
    static uint8_t rec[16 + 9 + MAX_FRAME];      /* single-threaded (v2x_task): keep 1.6 kB off the task stack */
    uint32_t incl = 9 + r->len;
    uint32_t h[4] = { (uint32_t)(r->dev_ms / 1000), (uint32_t)(r->dev_ms % 1000) * 1000, incl, incl };
    /* radiotap: version 0, length 9, present: dBm antenna signal */
    const uint8_t rt[9] = { 0, 0, 9, 0, 0x20, 0, 0, 0, (uint8_t)r->rssi };
    memcpy(rec, h, 16); memcpy(rec + 16, rt, 9); memcpy(rec + 25, r->b, r->len);
    uint32_t n = 16 + incl;
    if (cap_off + n > cap->size) { cap_full = true; ESP_LOGW(TAG, "capture slot full"); return; }
    while (cap_off + n > cap_erased) { esp_partition_erase_range(cap, cap_erased, 4096); cap_erased += 4096; }
    esp_partition_write(cap, cap_off, rec, n);
    cap_off += n;
}
#else
static void cap_open(void) {}
static void cap_put(const rx_t *r) { (void)r; }
#endif

/* ---------------------------------------------------------------- receive */
static void on_rx(void *buf, wifi_promiscuous_pkt_type_t type)
{
    const wifi_promiscuous_pkt_t *p = buf;
    if (type != WIFI_PKT_DATA || p->rx_ctrl.rx_state) return;
    uint16_t len = p->rx_ctrl.dump_len;
    if (len < 40 || len > MAX_FRAME) return;
    /* LLC/SNAP behind a 24- or 26-byte header (QoS data) with the ITS-G5 ethertype */
    const uint8_t *b = p->payload;
    if (!((b[30] == 0x89 && b[31] == 0x47) || (b[32] == 0x89 && b[33] == 0x47))) return;
    rx_t *r = malloc(sizeof *r + len);
    if (!r) { portENTER_CRITICAL(&mux); n_drop++; portEXIT_CRITICAL(&mux); return; }
    r->dev_ms = dev_ms(); r->rssi = (int8_t)p->rx_ctrl.rssi; r->len = len;
    memcpy(r->b, b, len);
    if (xQueueSend(q, &r, 0) != pdTRUE) { free(r); portENTER_CRITICAL(&mux); n_drop++; portEXIT_CRITICAL(&mux); }
}

static void v2x_task(void *arg)
{
    (void)arg;
    static char l[400];
    for (;;) {
        rx_t *r;
        if (xQueueReceive(q, &r, portMAX_DELAY) != pdTRUE) continue;
        cap_put(r);
        bool ble_ok = ble_v2x_frame(r->dev_ms, r->b, r->len);
        v2x_msg_t m;
        bool own = false, wrote_line = false;
        if (v2x_decode(r->b, r->len, &m)) {
            portENTER_CRITICAL(&mux);
            double la = car_lat, lo = car_lon, kmh = car_kmh;
            portEXIT_CRITICAL(&mux);
            own = v2x_ego_feed(&ego, &m, r->dev_ms, la, lo, kmh);
            /* which sender is the own car, for the app's map; again every 10 s for an app that connects later */
            static uint8_t told[6]; static int64_t told_at = -10000;
            if (own && (memcmp(told, m.mac, 6) || r->dev_ms - told_at >= 10000)) {
                ble_say("v2x own %02x:%02x:%02x:%02x:%02x:%02x", m.mac[0], m.mac[1], m.mac[2], m.mac[3], m.mac[4], m.mac[5]);
                memcpy(told, m.mac, 6); told_at = r->dev_ms;
            }
            /* 1 line/s: at the full ~3 Hz the 512 kB upload buffer is full after 12 min without WLAN
             * and overwrites the OBD rows too; the capture keeps every frame. A changed light or pedal/ACC
             * state is written at once, so short blinks and brake taps are not lost. */
            static int64_t last_line = -1000;
            static int last_lights = -1, last_ctl = -1;
            bool changed = (m.lights >= 0 && m.lights != last_lights) || (m.accel_ctl >= 0 && m.accel_ctl != last_ctl);
            if (own && m.cam && (changed || r->dev_ms - last_line >= 1000) && v2x_line(&m, r->dev_ms, l, sizeof l)) {
                storage_append(l); wrote_line = true; last_line = r->dev_ms;
                if (m.lights >= 0) last_lights = m.lights;
                if (m.accel_ctl >= 0) last_ctl = m.accel_ctl;
            }
        }
        portENTER_CRITICAL(&mux);
        n_frames++;
        if (own) { n_ego++; rssi_ego_sum += r->rssi; }
        if (wrote_line) n_cam_lines++;
        if (!ble_ok) n_ble_lost++;
        portEXIT_CRITICAL(&mux);
        free(r);
    }
}

/* ---------------------------------------------------------------- radio & BLE coexistence */
/* The ESP32-C5 has one RF transceiver shared between 5.9 GHz 802.11p and 2.4 GHz BLE. While 802.11p
 * promiscuous mode is locked on 5900 MHz, BLE cannot transmit or receive at all, so a continuous lock
 * drops iOS connections after ~0.7-1.4 s. Time-sharing the radio in short slices keeps both active:
 *   - disconnected: 1230 ms Car2X / 500 ms BLE (~71 % Car2X, ~12 beacons per BLE window for fast connect)
 *   - connected:     260 ms Car2X / 150 ms BLE (~60 % Car2X, well below iOS's 700 ms timeout cliff)
 *   - BLE off:       100 % Car2X (no pauses)
 * Periods (1730 ms, 410 ms) are non-harmonic with 1 Hz / 3 Hz CAM rates so no sender stays in a blind spot. */
#define DISC_SNIFF_MS 1230
#define DISC_BLE_MS    500
#define CONN_SNIFF_MS  260
#define CONN_BLE_MS    150
#define CONN_BLE_MAX   300

static void phy_up(void)
{
    if (phy_on) return;
    esp_err_t e = esp_wifi_start();
    wifi_promiscuous_filter_t f = { .filter_mask = WIFI_PROMIS_FILTER_MASK_DATA };
    esp_wifi_set_promiscuous_filter(&f);
    esp_wifi_set_promiscuous_rx_cb(on_rx);
    esp_wifi_set_promiscuous(true);
    phy_11p_set(1, 0);
    esp_err_t c = esp_wifi_set_channel(140, WIFI_SECOND_CHAN_NONE);   /* a 5 GHz channel first, then the PHY to 5900 MHz */
    phy_change_channel(V2X_MHZ, 1, 0, 0);
    phy_on = true;
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&mux);
    rx_since_us = now;
    if (!rx_t0_us) rx_t0_us = now;
    portEXIT_CRITICAL(&mux);
    if (!logged_start || e != ESP_OK || c != ESP_OK) {
        ESP_LOGI(TAG, "listening on %d MHz (start %s, channel %s)", V2X_MHZ, esp_err_to_name(e), esp_err_to_name(c));
        logged_start = true;
    }
}

static void phy_down(void)
{
    if (!phy_on) return;
    esp_wifi_set_promiscuous(false);
    phy_11p_set(0, 0);
    esp_wifi_stop();
    phy_on = false;
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&mux);
    if (rx_since_us) { rx_on_us += now - rx_since_us; rx_since_us = 0; }
    portEXIT_CRITICAL(&mux);
}

static void add_ble_lost(uint32_t lost)
{
    if (!lost) return;
    portENTER_CRITICAL(&mux);
    n_ble_lost += lost;
    portEXIT_CRITICAL(&mux);
}

static void coex_wait(int ms)
{
    if (ms > 0) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(ms));
}

static void coex_task(void *arg)
{
    (void)arg;
    for (;;) {
        xSemaphoreTake(radio_mtx, portMAX_DELAY);
        if (!wanted) {
            phy_down();
            xSemaphoreGive(radio_mtx);
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        int st = ble_v2x_state();
        if (st == BLE_V2X_OFF) {
            phy_up();
            xSemaphoreGive(radio_mtx);
            coex_wait(1000);
            continue;
        }
        if (st == BLE_V2X_HOLD) {
            phy_down();
            xSemaphoreGive(radio_mtx);
            add_ble_lost(ble_v2x_drain(100));
            coex_wait(100);
            continue;
        }
        int sniff_ms = (st == BLE_V2X_CONN) ? CONN_SNIFF_MS : DISC_SNIFF_MS;
        int ble_ms   = (st == BLE_V2X_CONN) ? CONN_BLE_MS   : DISC_BLE_MS;
        phy_up();
        xSemaphoreGive(radio_mtx);

        int64_t end = esp_timer_get_time() + (int64_t)sniff_ms * 1000;
        while (wanted && ble_v2x_state() == st) {
            int left = (int)((end - esp_timer_get_time()) / 1000);
            if (left <= 0) break;
            coex_wait(left > 50 ? 50 : left);
        }

        xSemaphoreTake(radio_mtx, portMAX_DELAY);
        phy_down();
        bool still = wanted;
        xSemaphoreGive(radio_mtx);
        if (!still) continue;

        /* BLE window: drain queued Car2X frames first, then let BLE service keepalive & commands */
        int64_t ble_t0 = esp_timer_get_time();
        add_ble_lost(ble_v2x_drain(ble_ms));
        int64_t ble_end = ble_t0 + (int64_t)ble_ms * 1000;
        int64_t ble_max = ble_t0 + (int64_t)(st == BLE_V2X_CONN ? CONN_BLE_MAX : ble_ms) * 1000;
        while (wanted && ble_v2x_state() == st) {
            int64_t now = esp_timer_get_time();
            int64_t target = (st == BLE_V2X_CONN && ble_v2x_busy()) ? ble_max : ble_end;
            int left = (int)((target - now) / 1000);
            if (left <= 0) break;
            coex_wait(left > 30 ? 30 : left);
            if (st == BLE_V2X_CONN && left >= 30) add_ble_lost(ble_v2x_drain(left));
        }
    }
}

void v2x_coex_kick(void)
{
    if (coex_h) xTaskNotifyGive(coex_h);
}

void v2x_radio_start(void)
{
    if (wanted) return;
    if (!q) {
        q = xQueueCreate(24, sizeof(rx_t *));
        radio_mtx = xSemaphoreCreateMutex();
        cap_open();
        esp_log_level_set("wifi", ESP_LOG_WARN);     /* avoid per-slice start/stop log flood */
        xTaskCreate(v2x_task, "v2x", 4096, NULL, 3, NULL);
        xTaskCreate(coex_task, "v2xcoex", 3072, NULL, 4, &coex_h);
    }
    net_hold(true);                                    /* the WLAN gives the radio up */
    xSemaphoreTake(radio_mtx, portMAX_DELAY);
    logged_start = false;
    wanted = true;
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&mux);
    rx_t0_us = now; rx_on_us = 0; rx_since_us = 0;
    portEXIT_CRITICAL(&mux);
    xSemaphoreGive(radio_mtx);
    v2x_coex_kick();
}

void v2x_radio_stop(void)
{
    win_t0 = -1;                                       /* stopped from outside: an open window must not restart it */
    if (!radio_mtx) return;
    if (wanted) {
        xSemaphoreTake(radio_mtx, portMAX_DELAY);
        wanted = false;
        phy_down();
        xSemaphoreGive(radio_mtx);
        v2x_coex_kick();
    }
    net_hold(false);                 /* also with Car2X already off: an open window may hold the WLAN */
}

void v2x_car(double lat, double lon, double kmh)
{
    portENTER_CRITICAL(&mux);
    car_lat = lat; car_lon = lon; car_kmh = kmh;
    portEXIT_CRITICAL(&mux);
}

/* WLAN window: the radio goes to the WLAN for one upload attempt, then back to Car2X if it was running.
 * The caller keeps reading OBD meanwhile. */

static SemaphoreHandle_t win_mtx;                      /* drive loop and BLE task both open windows */
static StaticSemaphore_t win_mtx_buf;

static void win_lock(void)
{
    if (!win_mtx) win_mtx = xSemaphoreCreateMutexStatic(&win_mtx_buf);
    xSemaphoreTake(win_mtx, portMAX_DELAY);
}

void v2x_window_begin(bool road)
{
    win_lock();
    if (win_t0 < 0) {
        char ssid[33]; int64_t jolt;
        net_status(ssid, sizeof ssid, &win_before, &jolt);
        bool was = wanted;
        if (was) v2x_radio_stop();
        storage_rotate();
        if (road) net_flush_road(); else net_flush(0); /* only asks: the net task does the attempt */
        win_was = was;
        win_t0 = dev_ms();
    }
    xSemaphoreGive(win_mtx);
}

static void window_end(void)                           /* win_mtx held */
{
    char ssid[33]; int64_t jolt, after;
    net_status(ssid, sizeof ssid, &after, &jolt);
    int64_t t0 = win_t0;
    win_t0 = -1;
    if (win_was) v2x_radio_start();
    last_win_ms = dev_ms() - t0;
    last_win_ok = after != win_before;
    ESP_LOGI(TAG, "WLAN window: %lld ms, upload %s", (long long)last_win_ms, last_win_ok ? "done" : "not done");
}

/* Every round: closes the window once the attempt is over and the WLAN has let go, so that
 * v2x_radio_start() does not wait in net_hold(). True while the window is open. */
bool v2x_window_poll(void)
{
    win_lock();
    bool open = win_t0 >= 0;
    if (open && net_flush_done() && (!win_was || net_release())) { window_end(); open = false; }
    xSemaphoreGive(win_mtx);
    return open;
}

/* Blocking window (app "Upload now", bench). Returns the time it took. */
int64_t v2x_window(int timeout_s)
{
    int64_t t0 = dev_ms();
    v2x_window_begin(false);
    while (v2x_window_poll() && dev_ms() - t0 < timeout_s * 1000LL) vTaskDelay(pdMS_TO_TICKS(200));
    win_lock();
    if (win_t0 >= 0) window_end();                     /* timed out: Car2X back, net_hold waits for the attempt */
    xSemaphoreGive(win_mtx);
    return dev_ms() - t0;
}

void v2x_wifi_scan(void)
{
    bool was = wanted;
    if (was) v2x_radio_stop();
    net_scan();
    if (was) v2x_radio_start();
}

/* the counters into a round's line, then from zero */
size_t v2x_round_fields(char *line, size_t cap_, size_t n)
{
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&mux);
    uint32_t fr = n_frames, eg = n_ego, dr = n_drop, cl = n_cam_lines, bl = n_ble_lost; int32_t rs = rssi_ego_sum;
    n_frames = n_ego = n_drop = n_cam_lines = n_ble_lost = 0; rssi_ego_sum = 0;
    if (rx_since_us) { rx_on_us += now - rx_since_us; rx_since_us = now; }
    int64_t on_us = rx_on_us, span_us = rx_t0_us ? now - rx_t0_us : 0;
    rx_on_us = 0; rx_t0_us = now;
    portEXIT_CRITICAL(&mux);
    n = lp_field(line, cap_, n, "v2x_frames", fr);
    n = lp_field(line, cap_, n, "v2x_ego", eg);
    if (eg) n = lp_field(line, cap_, n, "v2x_rssi_ego", (double)rs / eg);
    if (dr) n = lp_field(line, cap_, n, "v2x_drop", dr);
    if (bl) n = lp_field(line, cap_, n, "v2x_ble_lost", bl);
    if (span_us > 100000) {
        int pct = (int)(on_us * 100 / span_us);
        if (pct > 100) pct = 100;
        n = lp_field(line, cap_, n, "v2x_rx_pct", pct);
    }
    n = lp_field(line, cap_, n, "v2x_cam_lines", cl);
#ifdef CONFIG_LOGGER_V2X_CAPTURE
    n = lp_field(line, cap_, n, "v2x_cap_kb", cap_off / 1024);
#endif
    n = lp_field(line, cap_, n, "v2x_changes", ego.changes);
    n = lp_field(line, cap_, n, "heap_min_kb", esp_get_minimum_free_heap_size() / 1024);
    if (last_win_ms >= 0) {
        n = lp_field(line, cap_, n, "v2x_win_ms", (double)last_win_ms);
        n = lp_field(line, cap_, n, "v2x_win_ok", last_win_ok);
        last_win_ms = -1;
    }
    return n;
}

#ifdef CONFIG_LOGGER_V2X_CAPTURE
/* On the desk (no car): 30 s listening, a WLAN window, again - twenty times, everything on the console. */
void v2x_bench(bool (*car)(void))
{
    ESP_LOGW(TAG, "bench test: 20 x (30 s Car2X, WLAN upload window)");
    for (int i = 1; i <= 20; i++) {
        /* A car on the bus (the USB set-up in the car, pin 16 not wired) ends the desk test. Without
         * this the first 13 minutes of every drive went unread. car() returns once the car stops answering. */
        if (car()) { ESP_LOGW(TAG, "bench test ended: a car answered"); return; }
        v2x_radio_start();
        for (int k = 0; k < 6; k++) {
            vTaskDelay(pdMS_TO_TICKS(5000));
            static char l[300]; size_t n = v2x_round_fields(l, sizeof l, 0);
            l[n] = 0;
            ESP_LOGI(TAG, "cycle %d: %s, heap now %u", i, l, (unsigned)esp_get_free_heap_size());
            if (vbat_read() > 6.0) esp_restart();
        }
        v2x_window(30);
    }
    v2x_radio_stop();
    ESP_LOGW(TAG, "bench test done");
}
#endif
#endif
