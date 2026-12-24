/* Capture build: every ITS-G5 frame into the free firmware slot, and the desk test that goes with it. */
#include "sdkconfig.h"
#ifdef CONFIG_LOGGER_V2X_CAPTURE
#include <string.h>
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "logger.h"
#include "v2x_priv.h"

static const char *TAG = "v2x";
static const esp_partition_t *cap;    /* the firmware slot not running */
static uint32_t cap_off, cap_erased;  /* write position, end of the erased part */
static bool cap_full;

/* ---------------------------------------------------------------- capture into the free firmware slot */
void cap_open(void)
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

void cap_put(const rx_t *r)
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

void v2x_cap_stop(void) { cap_full = true; }

uint32_t v2x_cap_kb(void) { return cap_off / 1024; }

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
            if (vbat_read() > VBAT_NO_SUPPLY) esp_restart();
        }
        v2x_window(30);
    }
    v2x_radio_stop();
    ESP_LOGW(TAG, "bench test done");
}
#endif
