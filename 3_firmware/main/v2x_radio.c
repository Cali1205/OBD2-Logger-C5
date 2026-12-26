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
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "logger.h"
#include "v2x.h"
#include "v2x_priv.h"

void phy_11p_set(int enable, int unknown);
void phy_change_channel(int mhz, int a, int b, int c);

static const char *TAG = "v2x";
#define V2X_MHZ 5900                  /* G5CC, the control channel CAMs go out on */

static QueueHandle_t q;
static SemaphoreHandle_t radio_mtx;
static TaskHandle_t coex_h;
static volatile bool wanted;
static volatile uint32_t n_stops;                      /* calls of v2x_radio_stop() */
static bool phy_on, logged_start;

/* counters since the last round's fields; the car as OBD last saw it */
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static uint32_t n_frames, n_ego, n_drop, n_cam_lines, n_ble_lost;
static int32_t rssi_ego_sum;
static int64_t rx_since_us, rx_on_us, rx_t0_us;
static double car_lat = NAN, car_lon = NAN, car_kmh = NAN;
static v2x_ego_t ego;
static v2x_park_t park;                                /* v2x_task's while parked is set */
static volatile bool parked, driven_off;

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
            if (parked && v2x_drove_off(&park, &m, r->rssi, r->dev_ms)) driven_off = true;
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
    n_stops++;
    v2x_window_cancel();                               /* stopped from outside: an open window must not restart it */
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

void v2x_park(double lat, double lon)
{
    parked = false;
    v2x_car(NAN, NAN, NAN);                            /* no other car nearby is taken for the own one */
    park = (v2x_park_t){ .lat = lat, .lon = lon };
    driven_off = false;
    parked = true;
}

bool v2x_driven_off(void) { return driven_off; }

bool v2x_radio_wanted(void) { return wanted; }
uint32_t v2x_radio_stops(void) { return n_stops; }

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
    n = lp_field(line, cap_, n, "v2x_cap_kb", v2x_cap_kb());
#endif
    n = lp_field(line, cap_, n, "v2x_changes", ego.changes);
    n = lp_field(line, cap_, n, "heap_min_kb", esp_get_minimum_free_heap_size() / 1024);
    return v2x_window_fields(line, cap_, n);
}

#endif
