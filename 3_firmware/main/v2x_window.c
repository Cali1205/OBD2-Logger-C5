/* The WLAN window: Car2X hands the radio over for one upload attempt. */
#include "sdkconfig.h"
#ifdef CONFIG_LOGGER_V2X
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "logger.h"
#include "v2x_priv.h"

static const char *TAG = "v2x";
static int64_t last_win_ms = -1; static int last_win_ok = -1;
static int64_t win_t0 = -1, win_before;          /* WLAN window open since (dev ms), -1: closed */
static bool win_was;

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
        bool was = v2x_radio_wanted();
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
    bool was = v2x_radio_wanted();
    if (was) v2x_radio_stop();
    uint32_t stops = v2x_radio_stops();
    net_scan();
    if (was && v2x_radio_stops() == stops) v2x_radio_start();   /* not if the car went to sleep meanwhile */
}

void v2x_window_cancel(void) { win_t0 = -1; }

size_t v2x_window_fields(char *line, size_t cap, size_t n)
{
    if (last_win_ms >= 0) {
        n = lp_field(line, cap, n, "v2x_win_ms", (double)last_win_ms);
        n = lp_field(line, cap, n, "v2x_win_ok", last_win_ok);
        last_win_ms = -1;
    }
    return n;
}
#endif
