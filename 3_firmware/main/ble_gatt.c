/* Bluetooth LE link to the app: live values, status and configuration as text lines.
 *
 * One service with two characteristics, built like the Nordic UART service: the phone writes command
 * lines to RX, the logger answers and reports on TX by notification. Every message ends with '\n'
 * and may span several notifications; the protocol is in ../../7_ios_app/PROTOCOL.md.
 *
 * Writing commands, subscribing and receiving need an encrypted, authenticated link (LE Secure Connections
 * with the six-digit ble_pin from CONFIG.TXT). A phone can pair only in the minutes after the logger was plugged in, or
 * on the bench; bonded phones reconnect at any time. */
#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "nvs.h"
#include "ble_priv.h"

static const char *TAG = "ble";
void ble_store_config_init(void);

/* 0BD20001-C5A1-4E2B-9F6D-3A7C1E0B5D01 and its siblings ...0002 (RX) and ...0003 (TX), little endian */
#define UUID(n) BLE_UUID128_INIT(0x01, 0x5D, 0x0B, 0x1E, 0x7C, 0x3A, 0x6D, 0x9F, 0x2B, 0x4E, 0xA1, 0xC5, n, 0x00, 0xD2, 0x0B)
static const ble_uuid128_t SVC_UUID = UUID(0x01), RX_UUID = UUID(0x02), TX_UUID = UUID(0x03), OTA_UUID = UUID(0x04);

ble_link_t ble_link = { .conn = BLE_HS_CONN_HANDLE_NONE };

static void advertise(void);

/* ------------------------------------------------------------------ GATT */

static char w[520];          /* what the phone writes: NimBLE's host task takes one write at a time */

static int chr_access(uint16_t ch, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)ch; (void)attr; (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        /* a read of TX is how the app makes the phone pair before it subscribes */
        char s[16];
        ble_state_name(s, sizeof s);
        return os_mbuf_append(ctxt->om, s, strlen(s)) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
    }
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    uint16_t n = 0;
    if (OS_MBUF_PKTLEN(ctxt->om) >= sizeof w) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    if (ble_hs_mbuf_to_flat(ctxt->om, w, sizeof w - 1, &n)) return BLE_ATT_ERR_UNLIKELY;
    w[n] = 0;
    /* several lines in one write are several commands */
    for (char *p = w, *nl; *p; p = nl + 1) {
        nl = strchr(p, '\n');
        if (nl) *nl = 0;
        cmd_t one;
        if (strlcpy(one.s, p, sizeof one.s) >= sizeof one.s) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        /* a short wait in the host task beats losing a line of a configuration batch */
        if (xQueueSend(ble_cmd_q, &one, pdMS_TO_TICKS(200)) != pdTRUE) return BLE_ATT_ERR_PREPARE_QUEUE_FULL;
        if (!nl) break;
    }
    return 0;
}

static int ota_access(uint16_t ch, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)ch; (void)attr; (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    uint16_t n = 0;
    if (ble_hs_mbuf_to_flat(ctxt->om, w, sizeof w, &n)) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    return ota_feed((const uint8_t *)w, n) ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static const struct ble_gatt_svc_def services[] = {
    { .type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &SVC_UUID.u,
      .characteristics = (struct ble_gatt_chr_def[]) {
          { .uuid = &RX_UUID.u, .access_cb = chr_access,
            .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN },
          { .uuid = &TX_UUID.u, .access_cb = chr_access, .val_handle = &ble_link.tx_handle,
            .flags = BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC | BLE_GATT_CHR_F_READ_AUTHEN |
                     BLE_GATT_CHR_F_NOTIFY_INDICATE_ENC | BLE_GATT_CHR_F_NOTIFY_INDICATE_AUTHEN },   /* the CCCD too */
          { .uuid = &OTA_UUID.u, .access_cb = ota_access,
            .flags = BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN },
          { 0 } } },
    { 0 },
};

/* ------------------------------------------------------------------ GAP */

static int on_gap(struct ble_gap_event *ev, void *arg)
{
    (void)arg;
    struct ble_gap_conn_desc d;
    switch (ev->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (ev->connect.status) { advertise(); break; }
        ble_link.conn = ev->connect.conn_handle;
        ESP_LOGI(TAG, "phone connected");
        /* longer packets and the 2 Mbit radio, where the phone has them: the sniffer streams a lot */
        ble_gap_set_data_len(ble_link.conn, 251, 2120);
        ble_gap_set_prefered_le_phy(ble_link.conn, BLE_GAP_LE_PHY_2M_MASK | BLE_GAP_LE_PHY_1M_MASK, BLE_GAP_LE_PHY_2M_MASK | BLE_GAP_LE_PHY_1M_MASK, 0);
        ble_v2x_on_connect();
        break;
    case BLE_GAP_EVENT_CONN_UPDATE:
        if (ble_gap_conn_find(ev->conn_update.conn_handle, &d) == 0)
            ESP_LOGI(TAG, "conn params: itvl=%.1f ms lat=%u timeout=%u ms (st=%d)",
                     d.conn_itvl * 1.25, d.conn_latency, d.supervision_timeout * 10, ev->conn_update.status);
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "phone gone (reason 0x%x)", ev->disconnect.reason);
        ble_link.conn = BLE_HS_CONN_HANDLE_NONE; ble_link.subscribed = false;
        ble_link.relay = 0;
        ble_v2x_on_disconnect();
        ota_cancel();
        if (ble_link.running) advertise();
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        if (ble_link.running && ble_link.conn == BLE_HS_CONN_HANDLE_NONE) advertise();
        break;
    case BLE_GAP_EVENT_SUBSCRIBE:
        if (ev->subscribe.attr_handle == ble_link.tx_handle) ble_link.subscribed = ev->subscribe.cur_notify;
        ble_v2x_on_subscribe(ev);
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        ESP_LOGI(TAG, "link %s%s", ev->enc_change.status == 0 ? "encrypted" : "NOT encrypted",
                 ble_secured(ev->enc_change.conn_handle) ? ", authenticated" : "");
        break;
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        if (ev->passkey.params.action == BLE_SM_IOACT_DISP && esp_timer_get_time() < ble_link.pair_until_us) {
            struct ble_sm_io io = { .action = BLE_SM_IOACT_DISP, .passkey = (uint32_t)ble_link.active->ble_pin };
            ble_sm_inject_io(ev->passkey.conn_handle, &io);
            ESP_LOGI(TAG, "pairing: phone asks for the PIN from CONFIG.TXT");
        } else {
            ESP_LOGW(TAG, "pairing refused - only in the first minutes after plugging in");
            ble_gap_terminate(ev->passkey.conn_handle, BLE_ERR_AUTH_FAIL);
        }
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        /* the phone forgot its bond: start over, but only while pairing is open */
        if (esp_timer_get_time() >= ble_link.pair_until_us) return BLE_GAP_REPEAT_PAIRING_IGNORE;
        if (ble_gap_conn_find(ev->repeat_pairing.conn_handle, &d) == 0) ble_store_util_delete_peer(&d.peer_id_addr);
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    default:
        break;
    }
    return 0;
}

static void advertise(void)
{
    struct ble_hs_adv_fields f = { 0 };
    f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    f.uuids128 = (ble_uuid128_t *)&SVC_UUID; f.num_uuids128 = 1; f.uuids128_is_complete = 1;
    if (ble_gap_adv_set_fields(&f)) { ESP_LOGE(TAG, "advertising data"); return; }
    struct ble_hs_adv_fields r = { 0 };
    const char *name = ble_svc_gap_device_name();
    r.name = (const uint8_t *)name; r.name_len = strlen(name); r.name_is_complete = 1;
    /* 152.5 ms normally (Apple accessory guidelines); 30-50 ms with Car2X so phones catch the 500 ms BLE windows */
    struct ble_gap_adv_params p = { .conn_mode = BLE_GAP_CONN_MODE_UND, .disc_mode = BLE_GAP_DISC_MODE_GEN,
                                    .itvl_min = 244, .itvl_max = 244 };
#ifdef CONFIG_LOGGER_V2X
    if (ble_link.active->car2x) {
        p.itvl_min = 0x30; p.itvl_max = 0x50;
        /* the V2X Map app scans for its service: 31 bytes leave 11 for the name next to it */
        r.uuids128 = (ble_uuid128_t *)&ble_v2x_svc_uuid; r.num_uuids128 = 1; r.uuids128_is_complete = 0;
        if (r.name_len > 11) { r.name_len = 11; r.name_is_complete = 0; }
    }
#endif
    ble_gap_adv_rsp_set_fields(&r);
    int rc = ble_gap_adv_start(ble_link.own_addr_type, NULL, BLE_HS_FOREVER, &p, on_gap, NULL);
    if (rc && rc != BLE_HS_EALREADY) ESP_LOGE(TAG, "advertising did not start (%d)", rc);
}

/* A connection that breaks while it is being set up is reported before NimBLE frees it: with one connection
 * advertising cannot start again right there, and nothing else would try. ble_cmd.c calls this every second. */
void ble_adv_check(void)
{
    if (ble_link.running && ble_hs_synced() && ble_link.conn == BLE_HS_CONN_HANDLE_NONE && !ble_gap_adv_active()) advertise();
}

/* Tell bonded phones (especially iOS) to drop their cached GATT table when car2x toggles
 * between off (1 service) and on (2 services). */
static void check_gatt_changed(void)
{
    uint8_t cur_v = 1;
#ifdef CONFIG_LOGGER_V2X
    if (ble_link.active->car2x) cur_v = 2;
#endif
    nvs_handle_t h;
    uint8_t prev_v = 0;
    if (nvs_open("logger", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_get_u8(h, "gatt_v", &prev_v);
    if (prev_v != cur_v) {
        ble_svc_gatt_changed(0x0001, 0xFFFF);
        nvs_set_u8(h, "gatt_v", cur_v);
        nvs_commit(h);
        ESP_LOGI(TAG, "GATT layout changed (%u -> %u): Service Changed queued for bonded phones", prev_v, cur_v);
    }
    nvs_close(h);
}

static void on_sync(void)
{
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &ble_link.own_addr_type);
    check_gatt_changed();
    advertise();
}

/* The bond store is full. Outside the pairing time a stranger can still pair without the PIN (it gets nothing
 * from it): that must not push out the owner's phone. */
static int on_store_status(struct ble_store_status_event *ev, void *arg)
{
    int t = ev->event_code == BLE_STORE_EVENT_OVERFLOW ? ev->overflow.obj_type : -1;
    bool bond = t == BLE_STORE_OBJ_TYPE_OUR_SEC || t == BLE_STORE_OBJ_TYPE_PEER_SEC || t == BLE_STORE_OBJ_TYPE_PEER_ADDR;
    if (bond && esp_timer_get_time() >= ble_link.pair_until_us) return BLE_HS_ESTORE_CAP;
    return ble_store_util_status_rr(ev, arg);
}

static void on_reset(int reason) { ESP_LOGW(TAG, "host reset (%d)", reason); }

static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();                 /* returns after nimble_port_stop() */
    nimble_port_freertos_deinit();
}

/* ------------------------------------------------------------------ API */

void ble_start(cfg_t *c, int pair_window_s, uint32_t epoch)
{
    if (ble_link.running) return;
    ble_link.active = c;
    ble_link.boot_epoch = epoch;
    ble_link.main_task = xTaskGetCurrentTaskHandle();
    ble_link.pair_until_us = pair_window_s < 0 ? INT64_MAX : esp_timer_get_time() + (int64_t)pair_window_s * 1000000;
    ble_tx_setup();
    ble_cmd_init();
    ble_v2x_init();
    if (nimble_port_init() != ESP_OK) { ESP_LOGE(TAG, "NimBLE did not start"); return; }
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.store_status_cb = on_store_status;
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_DISPLAY_ONLY;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    if (ble_gatts_count_cfg(services) || ble_gatts_add_svcs(services)) { ESP_LOGE(TAG, "GATT table"); return; }
    if (!ble_v2x_add_services()) return;
    ble_svc_gap_device_name_set(c->ble_name);
    ble_store_config_init();
    ble_link.running = true;
    nimble_port_freertos_init(host_task);
    ESP_LOGI(TAG, "advertising as \"%s\"%s", c->ble_name, pair_window_s ? ", pairing open" : "");
}

void ble_stop(void)
{
    if (!ble_link.running) return;
    ble_link.running = false;
    if (ble_link.conn != BLE_HS_CONN_HANDLE_NONE) { ble_gap_terminate(ble_link.conn, BLE_ERR_REM_USER_CONN_TERM); vTaskDelay(pdMS_TO_TICKS(100)); }
    ble_gap_adv_stop();
    if (nimble_port_stop() == 0) nimble_port_deinit();
    ble_link.conn = BLE_HS_CONN_HANDLE_NONE; ble_link.subscribed = false;
    ble_v2x_on_stop();
}

bool ble_connected(void) { return ble_link.running && ble_link.conn != BLE_HS_CONN_HANDLE_NONE; }
