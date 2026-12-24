/* Car2X over Bluetooth: the stream service, its frame queue, and what BLE needs of the shared radio. */
#include "sdkconfig.h"
#ifdef CONFIG_LOGGER_V2X
#include <stdlib.h>
#include <string.h>
#include "esp_coexist.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ble_priv.h"

static const char *TAG = "ble";

/* The receiver service of V2X2MAP (github.com/pit711/V2X2MAP, bt_stream.c), so its V2X Map app works with the
 * logger as well: B6E57E90-12D8-4A47-9B21-3F00000000nn, little endian. ...02 streams every received frame as
 * "ITS5" | sec u32 LE | usec u32 LE | len u16 LE | 802.11 frame, cut at the notification size; ...04 is the address. */
#define V2X_UUID(n) BLE_UUID128_INIT(n, 0x00, 0x00, 0x00, 0x00, 0x3F, 0x21, 0x9B, 0x47, 0x4A, 0xD8, 0x12, 0x90, 0x7E, 0xE5, 0xB6)
const ble_uuid128_t ble_v2x_svc_uuid = V2X_UUID(0x01);
static const ble_uuid128_t V2X_STREAM_UUID = V2X_UUID(0x02), V2X_MAC_UUID = V2X_UUID(0x04);
static uint16_t v2x_handle;
static volatile bool v2x_subscribed;
typedef struct { uint16_t len; uint8_t data[]; } v2x_q_t;
static QueueHandle_t v2x_tx_q;
static volatile int64_t conn_at_us, sub_at_us;
static volatile bool tx_active;

static void v2x_tx_clear(void)
{
    if (!v2x_tx_q) return;
    v2x_q_t *f;
    while (xQueueReceive(v2x_tx_q, &f, 0) == pdTRUE) free(f);
}

static int v2x_access(uint16_t ch, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)ch; (void)attr; (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) return BLE_ATT_ERR_UNLIKELY;
    /* the address read is protected like the logger's TX: a phone that is not paired pairs here */
    uint8_t a[6] = { 0 }, be[6];
    ble_hs_id_copy_addr(ble_link.own_addr_type, a, NULL);
    for (int i = 0; i < 6; i++) be[i] = a[5 - i];      /* NimBLE keeps it little endian, the app shows it in order */
    return os_mbuf_append(ctxt->om, be, sizeof be) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
}

static const struct ble_gatt_svc_def v2x_services[] = {
    { .type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &ble_v2x_svc_uuid.u,
      .characteristics = (struct ble_gatt_chr_def[]) {
          { .uuid = &V2X_STREAM_UUID.u, .access_cb = v2x_access, .val_handle = &v2x_handle,
            .flags = BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_NOTIFY_INDICATE_ENC | BLE_GATT_CHR_F_NOTIFY_INDICATE_AUTHEN },
          { .uuid = &V2X_MAC_UUID.u, .access_cb = v2x_access,
            .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC | BLE_GATT_CHR_F_READ_AUTHEN },
          { 0 } } },
    { 0 },
};

void ble_v2x_init(void)
{
    if (!ble_link.active->car2x) return;
    if (!v2x_tx_q) v2x_tx_q = xQueueCreate(16, sizeof(v2x_q_t *));
    esp_coex_preference_set(ESP_COEX_PREFER_BT);
}

bool ble_v2x_add_services(void)
{
    if (ble_link.active->car2x && (ble_gatts_count_cfg(v2x_services) || ble_gatts_add_svcs(v2x_services))) { ESP_LOGE(TAG, "V2X GATT table"); return false; }
    return true;
}

void ble_v2x_on_connect(void)
{
    if (ble_link.active->car2x) {
        conn_at_us = esp_timer_get_time();
        sub_at_us = 0;
        v2x_coex_kick();
    }
}

void ble_v2x_on_disconnect(void)
{
    v2x_subscribed = false;
    conn_at_us = sub_at_us = 0;
    v2x_tx_clear();
    if (ble_link.active->car2x) v2x_coex_kick();
}

void ble_v2x_on_stop(void)
{
    v2x_subscribed = false;
    conn_at_us = sub_at_us = 0;
    v2x_tx_clear();
    v2x_coex_kick();
}

void ble_v2x_on_subscribe(const struct ble_gap_event *ev)
{
    if (ble_link.active->car2x) {
        if (ev->subscribe.attr_handle == v2x_handle) v2x_subscribed = ev->subscribe.cur_notify;
        ESP_LOGI(TAG, "subscribe: tx=%d v2x=%d", ble_link.subscribed, v2x_subscribed);
        if ((ble_link.subscribed || v2x_subscribed) && !sub_at_us) {
            sub_at_us = esp_timer_get_time();
            /* Ask for a 5 s supervision timeout once pairing/discovery has settled (on connect it collides
             * with iOS's DLE/PHY/encryption exchange). iOS caps peripheral requests at 6 s. */
            struct ble_gap_upd_params up = { .itvl_min = 0x18, .itvl_max = 0x28, .latency = 0, .supervision_timeout = 500 };
            ble_gap_update_params(ev->subscribe.conn_handle, &up);
        }
        v2x_coex_kick();
    }
}

void ble_v2x_tx_active(bool on) { tx_active = on; }

int ble_v2x_state(void)
{
    if (!ble_link.running) return BLE_V2X_OFF;
    if (ble_link.conn == BLE_HS_CONN_HANDLE_NONE) return BLE_V2X_DISC;
    if (ota_running() || ble_sniff_wanted()) return BLE_V2X_HOLD;
    int64_t now = esp_timer_get_time();
    /* Keep the radio on BLE right after connect so pairing (PIN entry), service discovery,
     * subscription, the 5 s supervision-timeout update, and the initial hello/time burst finish
     * cleanly. Capped at 25 s if a client never subscribes so Car2X can never stay paused forever. */
    bool sub = ble_link.subscribed || v2x_subscribed;
    if (!sub) return (now - conn_at_us < 25000000LL) ? BLE_V2X_HOLD : BLE_V2X_CONN;
    if (sub_at_us && now - sub_at_us < 2000000LL) return BLE_V2X_HOLD;
    return BLE_V2X_CONN;
}

bool ble_v2x_busy(void)
{
    return tx_active || (v2x_tx_q && uxQueueMessagesWaiting(v2x_tx_q) > 0);
}

/* Never waits: queues preformatted ITS5 frames during the Car2X slice so ble_v2x_drain() sends them
 * as soon as the BLE radio window opens (keeping NimBLE's msys pool free during 802.11p reception). */
bool ble_v2x_frame(int64_t dev_ms, const uint8_t *b, size_t n)
{
    uint16_t c = ble_link.conn;
    if (!v2x_subscribed || c == BLE_HS_CONN_HANDLE_NONE || !v2x_tx_q || !ble_secured(c)) return true;
    if (n > 1600) return false;
    v2x_q_t *f = malloc(sizeof *f + 14 + n);
    if (!f) return false;
    f->len = (uint16_t)(14 + n);
    uint32_t sec = (uint32_t)(dev_ms / 1000), usec = (uint32_t)(dev_ms % 1000) * 1000;
    memcpy(f->data, "ITS5", 4);
    for (int i = 0; i < 4; i++) { f->data[4 + i] = (uint8_t)(sec >> 8 * i); f->data[8 + i] = (uint8_t)(usec >> 8 * i); }
    f->data[12] = (uint8_t)n; f->data[13] = (uint8_t)(n >> 8);
    memcpy(f->data + 14, b, n);
    if (xQueueSend(v2x_tx_q, &f, 0) != pdTRUE) { free(f); return false; }
    return true;
}

uint32_t ble_v2x_drain(int max_ms)
{
    if (!v2x_tx_q) return 0;
    uint32_t lost = 0;
    int64_t deadline = esp_timer_get_time() + (int64_t)max_ms * 1000;
    v2x_q_t *f;
    while (esp_timer_get_time() < deadline) {
        /* Leave frames queued for the next BLE window if mbufs are tight and little time remains */
        if (os_msys_num_free() < 10 && deadline - esp_timer_get_time() < 20000) break;
        if (xQueueReceive(v2x_tx_q, &f, 0) != pdTRUE) break;
        uint16_t c = ble_link.conn;
        if (!v2x_subscribed || c == BLE_HS_CONN_HANDLE_NONE || !ble_secured(c)) { free(f); continue; }
        size_t chunk = ble_chunk(c);
        bool ok = true;
        for (size_t o = 0; o < f->len; o += chunk) {
            size_t k = f->len - o < chunk ? f->len - o : chunk;
            int rc = BLE_HS_ENOMEM;
            while (esp_timer_get_time() < deadline && ble_link.conn == c && v2x_subscribed) {
                if (os_msys_num_free() < 10) { vTaskDelay(pdMS_TO_TICKS(10)); continue; }
                struct os_mbuf *om = ble_hs_mbuf_from_flat(f->data + o, k);
                rc = om ? ble_gatts_notify_custom(c, v2x_handle, om) : BLE_HS_ENOMEM;   /* consumes om */
                if (rc != BLE_HS_ENOMEM && rc != BLE_HS_EBUSY) break;
                vTaskDelay(pdMS_TO_TICKS(10));
            }
            if (rc) { ok = false; break; }
        }
        if (!ok) lost++;
        free(f);
    }
    return lost;
}
#endif
