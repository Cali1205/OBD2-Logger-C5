/* Firmware update from the app over Bluetooth.
 *
 * "ota begin <size> <sha256>" opens the other app slot, the image then arrives as raw bytes on the OTA
 * characteristic. The phone keeps at most OTA_WINDOW bytes beyond the last "ota at <n>" in flight, so the
 * stream buffer here never overflows while the flash is being written. The new image boots once; it stays
 * only if it gets as far as having Bluetooth up (ota_confirm), otherwise the bootloader goes back to the old one. */
#include <stdio.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "mbedtls/sha256.h"
#include "logger.h"

static const char *TAG = "ota";
#define BUF_BYTES (OTA_WINDOW + 4096)

static StreamBufferHandle_t sb;
static esp_ota_handle_t handle;
static const esp_partition_t *part;
static mbedtls_sha256_context sha;
static uint8_t want[32];
static size_t total, got;
static volatile bool active, abort_req;

static void finish(bool ok, const char *why)
{
    if (!ok) {
        esp_ota_abort(handle);
        ble_say("err ota %s", why);
        ESP_LOGW(TAG, "update aborted: %s", why);
    }
    mbedtls_sha256_free(&sha);
    active = false;
}

static void ota_task(void *arg)
{
    (void)arg;
    static uint8_t buf[4096];
    size_t acked = 0;
    while (got < total) {
        size_t n = 0;                                           /* 15 s in short waits: a cancel applies at once */
        for (int i = 0; i < 60 && !n && !abort_req; i++) n = xStreamBufferReceive(sb, buf, sizeof buf, pdMS_TO_TICKS(250));
        if (abort_req) { finish(false, "cancelled"); goto out; }
        if (n == 0) { finish(false, "timeout, no data for 15 s"); goto out; }
        if (n > total - got) { finish(false, "more data than announced"); goto out; }
        if (esp_ota_write(handle, buf, n) != ESP_OK) { finish(false, "flash write failed"); goto out; }
        mbedtls_sha256_update(&sha, buf, n);
        got += n;
        if (got - acked >= 4096 || got == total) { acked = got; ble_say("ota at %u", (unsigned)got); }
    }
    uint8_t h[32];
    mbedtls_sha256_finish(&sha, h);
    if (memcmp(h, want, sizeof h)) { finish(false, "checksum does not match"); goto out; }
    if (esp_ota_end(handle) != ESP_OK) { ble_say("err ota image not valid"); mbedtls_sha256_free(&sha); active = false; goto out; }
    esp_app_desc_t d;
    if (esp_ota_get_partition_description(part, &d) != ESP_OK || strcmp(d.project_name, esp_app_get_description()->project_name)) {
        ble_say("err ota not a logger firmware"); mbedtls_sha256_free(&sha); active = false; goto out;
    }
    if (esp_ota_set_boot_partition(part) != ESP_OK) { ble_say("err ota cannot switch"); mbedtls_sha256_free(&sha); active = false; goto out; }
    ESP_LOGI(TAG, "update %s written, boots after restart", d.version);
    ble_say("ok ota done %s", d.version);
    mbedtls_sha256_free(&sha);
    active = false;
out:
    vTaskDelete(NULL);
}

static int hexval(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

const char *ota_begin(size_t size, const char *sha_hex)
{
    if (active) return "already running";
    if (strlen(sha_hex) != 64) return "sha256 must be 64 hex digits";
    for (int i = 0; i < 32; i++) {
        int a = hexval(sha_hex[2 * i]), b = hexval(sha_hex[2 * i + 1]);
        if (a < 0 || b < 0) return "sha256 must be 64 hex digits";
        want[i] = (uint8_t)(a * 16 + b);
    }
    part = esp_ota_get_next_update_partition(NULL);
    if (!part) return "no update slot (old partition table? flash once over USB)";
    if (size < 1024 || size > part->size) return "size does not fit the slot";
    if (!sb) sb = xStreamBufferCreate(BUF_BYTES, 1);
    if (!sb) return "out of memory";
    xStreamBufferReset(sb);
    const char *held = storage_release_ota_slot();
    if (held) return held;
    if (esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &handle) != ESP_OK) return "cannot open the update slot";
    mbedtls_sha256_init(&sha);
    mbedtls_sha256_starts(&sha, 0);
    total = size; got = 0; abort_req = false; active = true;
    if (xTaskCreate(ota_task, "ota", 4096, NULL, 4, NULL) != pdPASS) { esp_ota_abort(handle); mbedtls_sha256_free(&sha); active = false; return "out of memory"; }
    ESP_LOGI(TAG, "update of %u bytes into %s", (unsigned)size, part->label);
    return NULL;
}

bool ota_feed(const uint8_t *d, size_t n)
{
    if (!active) return false;
    if (xStreamBufferSend(sb, d, n, 0) != n) { abort_req = true; return false; }   /* the phone ignored the window */
    return true;
}

void ota_cancel(void) { if (active) abort_req = true; }

bool ota_running(void) { return active; }

void ota_confirm(void)
{
    esp_ota_img_states_t st;
    const esp_partition_t *run = esp_ota_get_running_partition();
    if (esp_ota_get_state_partition(run, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
        esp_ota_mark_app_valid_cancel_rollback();
        ESP_LOGI(TAG, "new firmware %s confirmed", esp_app_get_description()->version);
    }
}
