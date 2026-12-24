/* Sniffing over Bluetooth: the logger stops asking, listens only, and streams every frame to the app.
 * Meant for an OBD Y-cable next to another tester (e.g. OBDeleven) that the same phone talks to.
 *
 *   c 12.345678 17FC0076#0322F19055555555      one frame: seconds since start, identifier, data
 *   sniff lost 12                               frames that did not fit through Bluetooth so far
 *
 * The CAN controller runs listen-only: no ACK, no error frames, nothing sent. So the logger can neither
 * disturb the other tester nor wake the car. */
#include <inttypes.h>
#include <stdio.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "can_drv.h"
#include "logger.h"

static const char *TAG = "sniff";

#define QUEUE      384           /* frames waiting for Bluetooth (24 bytes each) */
#define FLUSH_MS   40            /* a half-full notification still goes out after this */
#define GONE_S     300           /* the app is away this long: back to logging */
#define ASLEEP_S   600           /* the car sleeps this long: back to logging, which then sleeps too */

static int line_of(char *b, size_t cap, const can_frame_t *f, int64_t t0)
{
    int64_t us = f->us - t0;
    int k = snprintf(b, cap, "c %" PRId64 ".%06" PRId64 " %0*" PRIX32 "#", us / 1000000, us % 1000000, f->ext ? 8 : 3, f->id);
    for (int i = 0; i < f->len && k + 3 < (int)cap; i++) k += snprintf(b + k, cap - k, "%02X", f->d[i]);
    b[k++] = '\n';
    return k;
}

void sniff_ble(double v_off)
{
    QueueHandle_t q = xQueueCreate(QUEUE, sizeof(can_frame_t));
    candrv_listen_only = true;
    bool up = q && candrv_start(q);
    candrv_listen_only = false;                 /* the logger's own start asks again: it must not be listen-only */
    if (!up) {
        ESP_LOGE(TAG, "CAN did not start");
        ble_sniff_off("CAN did not start");
        if (q) vQueueDelete(q);
        return;
    }
    char prev[16];
    ble_state_name(prev, sizeof prev);
    ble_state("sniff", vbat_read());
    ESP_LOGI(TAG, "listening for the app");
    led_rgb(0, 0, 6);

    static char buf[512];
    size_t n = 0, room = 0;
    int64_t t0 = esp_timer_get_time(), flushed = t0, checked = t0, gone_since = 0, low_since = 0;
    can_diag_t d; candrv_diag(&d);
    uint32_t rx0 = d.rx_total, sent = 0, lost_told = 0, test_left = 0;
    while (ble_sniff_wanted() && !ble_reboot_pending()) {
        can_frame_t f;
        bool got = xQueueReceive(q, &f, test_left ? 0 : pdMS_TO_TICKS(n ? 5 : 100)) == pdTRUE;
        if (!got && (test_left || (test_left = ble_sniff_test_frames()))) {
            /* bench test of the Bluetooth path: made-up frames as fast as they leave */
            f = (can_frame_t){ .us = esp_timer_get_time(), .id = 0x17FE0076, .ext = true, .len = 8,
                               .d = { 0x21, 0x5A, 0x5A, 0x5A, (uint8_t)(test_left >> 24), (uint8_t)(test_left >> 16), (uint8_t)(test_left >> 8), (uint8_t)test_left } };
            test_left--; got = true; rx0--;            /* not a lost frame from the bus */
        }
        int64_t now = esp_timer_get_time();
        if (!n) { room = ble_stream_chunk(); if (room > sizeof buf) room = sizeof buf; }   /* one full notification at a time */
        if (got) { n += (size_t)line_of(buf + n, sizeof buf - n, &f, t0); sent++; }
        if (n && (n + 48 > room || now - flushed > FLUSH_MS * 1000)) {
            ble_stream(buf, n);                         /* waits while Bluetooth is busy; the queue fills meanwhile */
            n = 0; flushed = esp_timer_get_time();
        }
        if (now - checked < 1000000) continue;
        checked = now;
        candrv_diag(&d);
        uint32_t lost = d.rx_total - rx0 - sent - (uint32_t)uxQueueMessagesWaiting(q);
        if (lost != lost_told && (int32_t)lost > 0) { ble_say("sniff lost %" PRIu32, lost); lost_told = lost; }
        gone_since = ble_connected() ? 0 : gone_since ? gone_since : now;
        double v = vbat_read();
        low_since = v >= VBAT_NO_SUPPLY && v < v_off ? (low_since ? low_since : now) : 0;   /* on USB (below 6 V) the car is not ours to protect */
        if (gone_since && now - gone_since > GONE_S * 1000000LL) ble_sniff_off("app gone");
        else if (low_since && now - low_since > ASLEEP_S * 1000000LL) ble_sniff_off("car asleep");
    }
    if (n) ble_stream(buf, n);
    candrv_stop();
    vQueueDelete(q);
    led_rgb(0, 0, 0);
    ESP_LOGI(TAG, "stopped after %" PRIu32 " frames", sent);
    ble_state(prev, vbat_read());
}
