/* The network task and the net_* API: when to join a WLAN, upload, report to jolt, or give the radio away.
 * While the car is read and the app offers it, the timer's uploads go through the phone instead. */
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "net_priv.h"

static TaskHandle_t task;
const cfg_t *net_cfg;
static volatile uint32_t req_gen, done_gen, scan_gen, scan_done;
volatile bool net_stopping, net_held;
static volatile bool busy;
static volatile bool road_req;                  /* the next upload attempt searches 2.4 GHz only */
static bool held_at;                            /* net_held as this pass of the task found it */

bool net_phone_go(void) { return !net_stopping && req_gen == done_gen && scan_gen == scan_done && net_held == held_at; }

static void net_task(void *arg)
{
    (void)arg;
    int64_t next_upload = dev_ms() + net_cfg->upload_every_s * 1000LL;
    int64_t next_phone = next_upload;               /* while held, the uploads through the phone */
    while (!net_stopping) {
        int64_t wait = next_upload - dev_ms();
        if (net_held && wait > next_phone - dev_ms()) wait = next_phone - dev_ms();
        /* with a jolt server: by the WLAN or by a phone that may offer it at any moment */
        if (net_cfg->jolt_url[0] && wait > net_cfg->jolt_every_s * 1000LL) wait = net_cfg->jolt_every_s * 1000LL;
        if (wifi_has_ip() && wait > KEEPALIVE_MS) wait = KEEPALIVE_MS;
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait > 0 ? wait : 0));
        if (net_stopping) break;
        held_at = net_held;
        if (held_at) {                                      /* Car2X has the radio: no scan, no upload, no keepalive */
            wifi_off();
            next_upload = dev_ms() + net_cfg->upload_every_s * 1000LL;
            done_gen = req_gen;
            scan_done = scan_gen;
            if (dev_ms() >= next_phone) {                   /* Bluetooth stays: the phone goes on */
                if ((ble_relay() & RELAY_INFLUX) && !run_phone() && !net_phone_go()) continue;
                next_phone = dev_ms() + net_cfg->upload_every_s * 1000LL;
            }
            if (!net_stopping) report_once();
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
            bool phone = false;
            /* by the timer the phone goes first; what was asked for goes over the WLAN. Not busy: net_hold()
             * does not wait for the phone. */
            if (gen == done_gen && (ble_relay() & RELAY_INFLUX)) {
                phone = run_phone();
                if (!net_phone_go()) continue;              /* wanted elsewhere meanwhile: look again */
            }
            if (!phone || (jolt_on() && !jolt_by_phone() && !wifi_has_ip())) {   /* or jolt still needs the WLAN */
                busy = true;
                bool road = road_req;
                road_req = false;
                run_once(road);
                busy = false;
            }
            done_gen = gen;
            next_upload = next_phone = dev_ms() + net_cfg->upload_every_s * 1000LL;
        }
        if (!net_stopping) report_once();
        wifi_keepalive();
    }
    wifi_off();
    task = NULL;
    vTaskDelete(NULL);
}

void net_start(const cfg_t *c, uint32_t ep)
{
    net_cfg = c; net_epoch = ep;
    net_wifi_init();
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
    net_held = true;
    if (!task) return true;
    xTaskNotifyGive(task);
    return !busy && !wifi_is_up();
}

void net_stop(void)
{
    if (!task) return;
    net_stopping = true;
    xTaskNotifyGive(task);
    /* longer than what may still run: joining a network (about 40 s with a 5 GHz scan) or one HTTP exchange
     * (15 s). The caller takes the card's power next. */
    for (int i = 0; i < 600 && task; i++) vTaskDelay(pdMS_TO_TICKS(100));
}

void net_hold(bool hold)
{
    net_held = hold;
    if (!task) return;
    xTaskNotifyGive(task);
    for (int i = 0; hold && (busy || wifi_is_up()) && i < 300; i++) vTaskDelay(pdMS_TO_TICKS(100));   /* let a running attempt end */
}

void net_scan(void)
{
    if (!task) { ble_say("wifi-end 0"); return; }
    uint32_t want = ++scan_gen;
    xTaskNotifyGive(task);
    for (int i = 0; i < 150 && (int32_t)(scan_done - want) < 0; i++) vTaskDelay(pdMS_TO_TICKS(200));
}

void net_status(char *ssid, size_t cap, int64_t *last_upload_ms, int64_t *last_jolt_ms)
{
    snprintf(ssid, cap, "%s", wifi_ssid_now());
    *last_upload_ms = net_last_ok_ms;
    *last_jolt_ms = net_last_report_ms;
}
