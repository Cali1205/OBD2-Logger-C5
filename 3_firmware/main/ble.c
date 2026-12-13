/* Bluetooth LE link to the app: live values, status and configuration as text lines.
 *
 * One service with two characteristics, built like the Nordic UART service: the phone writes command
 * lines to RX, the logger answers and reports on TX by notification. Every message ends with '\n'
 * and may span several notifications; the protocol is in ../../7_ios_app/PROTOCOL.md.
 *
 * Writing commands needs an encrypted, authenticated link (LE Secure Connections with the six-digit
 * ble_pin from CONFIG.TXT). A phone can pair only in the minutes after the logger was plugged in, or
 * on the bench; bonded phones reconnect at any time. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_app_desc.h"
#ifdef CONFIG_LOGGER_V2X
#include "esp_coexist.h"
#endif
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "nvs.h"
#include "logger.h"

static const char *TAG = "ble";
void ble_store_config_init(void);

/* 0BD20001-C5A1-4E2B-9F6D-3A7C1E0B5D01 and its siblings ...0002 (RX) and ...0003 (TX), little endian */
#define UUID(n) BLE_UUID128_INIT(0x01, 0x5D, 0x0B, 0x1E, 0x7C, 0x3A, 0x6D, 0x9F, 0x2B, 0x4E, 0xA1, 0xC5, n, 0x00, 0xD2, 0x0B)
static const ble_uuid128_t SVC_UUID = UUID(0x01), RX_UUID = UUID(0x02), TX_UUID = UUID(0x03), OTA_UUID = UUID(0x04);

#ifdef CONFIG_LOGGER_V2X
/* The receiver service of V2X2MAP (github.com/pit711/V2X2MAP, bt_stream.c), so its V2X Map app works with the
 * logger as well: B6E57E90-12D8-4A47-9B21-3F00000000nn, little endian. ...02 streams every received frame as
 * "ITS5" | sec u32 LE | usec u32 LE | len u16 LE | 802.11 frame, cut at the notification size; ...04 is the address. */
#define V2X_UUID(n) BLE_UUID128_INIT(n, 0x00, 0x00, 0x00, 0x00, 0x3F, 0x21, 0x9B, 0x47, 0x4A, 0xD8, 0x12, 0x90, 0x7E, 0xE5, 0xB6)
static const ble_uuid128_t V2X_SVC_UUID = V2X_UUID(0x01), V2X_STREAM_UUID = V2X_UUID(0x02), V2X_MAC_UUID = V2X_UUID(0x04);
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
#endif

#define CMD_MAX 260                       /* one command line; the longest real one is about 150 */
#define CMD_QUEUE 16
typedef struct { char s[CMD_MAX]; } cmd_t;

static cfg_t *active;                  /* the settings the logger runs with */
static cfg_t staged;                   /* what the app has set since; saved with "save" */
static bool staged_valid;
static cfg_t saved;                    /* saved since boot, applies after the restart: the app shows this, not active */
static bool saved_valid;
static uint16_t conn = BLE_HS_CONN_HANDLE_NONE, tx_handle;
static volatile bool subscribed, encrypted, running;
static uint8_t own_addr_type;
static int64_t pair_until_us;          /* INT64_MAX = always (bench), 0 = never */
static SemaphoreHandle_t tx_mtx;
static QueueHandle_t cmd_q;
static char state_name[16] = "boot";
static double vbat_last;
static uint32_t rounds;
static char last_round[4800];          /* sent again on connect, so the app shows values at once */
static volatile int64_t reboot_at_us;  /* the app asked for a restart; the main loop does it, this is the fallback */
static volatile bool sniff_wanted;     /* the app asked to listen to another tester (sniff_ble.c) */
static volatile uint32_t sniff_test;   /* made-up frames asked for, to measure the Bluetooth path on the bench */
static TaskHandle_t main_task;         /* woken when the app wants something of the main loop */
static uint32_t boot_epoch;            /* the device clock restarts with every power-on: kept summaries name theirs */

static void advertise(void);

/* ------------------------------------------------------------------ sending */

/* keep: buffers left for everything but the sniffer stream, so the app's commands still get through */
static void tx_raw(const char *p, size_t n, int keep)
{
    if (conn == BLE_HS_CONN_HANDLE_NONE || !subscribed) return;
    size_t chunk = ble_att_mtu(conn);
    chunk = chunk > 3 ? chunk - 3 : 20;
    while (n) {
        size_t k = n < chunk ? n : chunk;
        int rc = BLE_HS_ENOMEM;
        /* the sniffer stream waits longer instead of losing frames: its own queue counts what overflows */
        int waited = 0, limit = keep ? 1000 : 100;
        for (int tries = 0; tries < limit && conn != BLE_HS_CONN_HANDLE_NONE; tries++) {
            if (os_msys_num_free() <= keep && waited++ < 400) { vTaskDelay(pdMS_TO_TICKS(5)); tries--; continue; }
            struct os_mbuf *om = ble_hs_mbuf_from_flat(p, k);
            rc = om ? ble_gatts_notify_custom(conn, tx_handle, om) : BLE_HS_ENOMEM;   /* consumes om */
            if (rc != BLE_HS_ENOMEM && rc != BLE_HS_EBUSY) break;
            vTaskDelay(pdMS_TO_TICKS(10));                  /* controller buffers full: let them drain */
        }
        if (rc) { ESP_LOGW(TAG, "notify failed (%d), message cut", rc); return; }
        p += k; n -= k;
    }
}

static void tx_vline(const char *fmt, va_list ap)
{
    static char buf[sizeof last_round + 32];
    if (!subscribed) return;
    xSemaphoreTake(tx_mtx, portMAX_DELAY);
    int n = vsnprintf(buf, sizeof buf - 1, fmt, ap);
    if (n > 0) {
        if ((size_t)n > sizeof buf - 2) n = sizeof buf - 2;
        buf[n++] = '\n';
#ifdef CONFIG_LOGGER_V2X
        tx_active = true;
#endif
        tx_raw(buf, (size_t)n, 0);
#ifdef CONFIG_LOGGER_V2X
        tx_active = false;
#endif
    }
    xSemaphoreGive(tx_mtx);
}

static void tx_line(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void tx_line(const char *fmt, ...) { va_list ap; va_start(ap, fmt); tx_vline(fmt, ap); va_end(ap); }

void ble_say(const char *fmt, ...) { va_list ap; va_start(ap, fmt); tx_vline(fmt, ap); va_end(ap); }

/* JSON string body: quotes, backslashes and control characters escaped */
static void json_str(char *out, size_t cap, const char *in)
{
    size_t o = 0;
    for (; *in && o + 7 < cap; in++) {
        unsigned char c = (unsigned char)*in;
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = (char)c; }
        else if (c < 0x20) o += (size_t)snprintf(out + o, cap - o, "\\u%04x", c);
        else out[o++] = (char)c;
    }
    out[o] = 0;
}

static int64_t trip_ms = -1, charge_ms = -1;     /* start of the running trip/charge, -1: none */

static void send_status(void)
{
    char ssid[33], ssid_j[80], problem_j[180];
    int64_t up_ms, jolt_ms;
    net_status(ssid, sizeof ssid, &up_ms, &jolt_ms);
    json_str(ssid_j, sizeof ssid_j, ssid);
    json_str(problem_j, sizeof problem_j, net_problem());
    int64_t now = dev_ms();
    tx_line("status {\"state\":\"%s\",\"vbat\":%.2f,\"pending\":%s,\"wifi\":\"%s\",\"upload_s\":%lld,\"jolt_s\":%lld,"
            "\"uptime_s\":%lld,\"rounds\":%lu,\"fw\":\"%s\",\"heap\":%lu,\"pairing\":%s,\"vehicle\":\"%s\",\"card\":%s,"
            "\"trip_s\":%lld,\"charge_s\":%lld,\"wifi_err\":\"%s\",\"store\":\"%s\"}",
            state_name, vbat_last, storage_pending() ? "true" : "false", ssid_j,
            up_ms < 0 ? -1LL : (long long)((now - up_ms) / 1000), jolt_ms < 0 ? -1LL : (long long)((now - jolt_ms) / 1000),
            (long long)(now / 1000), (unsigned long)rounds,
            esp_app_get_description()->version, (unsigned long)esp_get_free_heap_size(),
            esp_timer_get_time() < pair_until_us ? "true" : "false", active->vehicle,
            storage_has_card() ? "true" : "false",
            trip_ms < 0 ? -1LL : (long long)((now - trip_ms) / 1000), charge_ms < 0 ? -1LL : (long long)((now - charge_ms) / 1000), problem_j,
            storage_has_card() ? "card" : storage_durable() ? "flash" : "ram");
}

static const char *type_name(cf_type_t t) { return t == CF_STR ? "str" : t == CF_INT ? "int" : "real"; }

static void send_config(void)
{
    const cfg_t *c = staged_valid ? &staged : saved_valid ? &saved : active;
    char v[200];
    for (size_t i = 0; i < cfg_nfields; i++) {
        const cfg_field_t *f = &cfg_fields[i];
        cfg_get(c, f, v, sizeof v, true);
        double hi = f->type == CF_STR ? f->size - 1 : f->max;
        tx_line("meta %s %s %g %g %d", f->key, type_name(f->type), f->min, hi, f->secret);
        tx_line("cfg %s=%s", f->key, v);
    }
    tx_line("cfg-end %s", staged_valid ? "unsaved" : "saved");
}

/* ------------------------------------------------------------------ kept summaries */

/* The last trips and charges stay in NVS, so the app gets them on its next connect even without a
 * card and with the phone out of range when they ended. Slot "sN" holds "<epoch> T|C <start_ms> <fields>". */
#define KEPT 8

static void keep_summary(uint32_t epoch, const char *stored)
{
    nvs_handle_t h; uint8_t next = 0; char key[4];
    if (nvs_open("sums", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_get_u8(h, "next", &next);
    snprintf(key, sizeof key, "s%u", (unsigned)(next % KEPT));
    char *v = malloc(strlen(stored) + 8);
    if (v) {
        sprintf(v, "%03X %s", (unsigned)(epoch & 0xFFF), stored);
        if (nvs_set_str(h, key, v) == ESP_OK) nvs_set_u8(h, "next", (uint8_t)((next + 1) % KEPT));
        nvs_commit(h);
        free(v);
    }
    nvs_close(h);
}

void ble_keep(uint32_t epoch, const char *stored) { keep_summary(epoch, stored); }

/* oldest first; "ago_s" tells the app when it began, which only this power-on's clock can say */
static void replay_summaries(void)
{
    static char v[640];
    nvs_handle_t h; uint8_t next = 0; char key[4];
    if (nvs_open("sums", NVS_READONLY, &h) != ESP_OK) return;
    nvs_get_u8(h, "next", &next);
    for (unsigned i = 0; i < KEPT; i++) {
        size_t len = sizeof v;
        snprintf(key, sizeof key, "s%u", (next + i) % KEPT);
        if (nvs_get_str(h, key, v, &len) != ESP_OK || len < 7 || v[3] != ' ' || v[5] != ' ') continue;
        const char *word = v[4] == 'T' ? "trip" : v[4] == 'C' ? "charge" : NULL;
        if (!word) continue;
        unsigned epoch = (unsigned)strtoul(v, NULL, 16);
        long long start = strtoll(v + 6, NULL, 10);
        if (epoch == boot_epoch && start <= dev_ms()) tx_line("%s %s,ago_s=%lld", word, v + 6, (dev_ms() - start) / 1000);
        else tx_line("%s %s", word, v + 6);
    }
    nvs_close(h);
}

/* ------------------------------------------------------------------ commands */

static void run_cmd(char *s)
{
    size_t l = strlen(s);
    while (l && (s[l - 1] == '\r' || s[l - 1] == '\n' || s[l - 1] == ' ')) s[--l] = 0;
    if (!l) return;
    ESP_LOGI(TAG, "cmd: %.*s", (int)strcspn(s, "="), s);       /* never the value: it may be a password */
    if (!strcmp(s, "hello")) {
        tx_line("hello %s %s", esp_app_get_description()->version, active->ble_name);
        send_status();
        if (last_round[0]) tx_line("%s", last_round);
        replay_summaries();
    }
    else if (!strcmp(s, "status")) send_status();
    else if (!strcmp(s, "config")) send_config();
    else if (!strncmp(s, "set ", 4)) {
        char *eq = strchr(s + 4, '=');
        if (!eq) { tx_line("err set missing '='"); return; }
        *eq = 0;
        const char *key = s + 4, *val = eq + 1;
        const cfg_field_t *f = cfg_find(key);
        if (!staged_valid) { staged = saved_valid ? saved : *active; staged_valid = true; }
        if (f && f->secret && !strcmp(val, "***")) { tx_line("ok set %s", key); return; }   /* unchanged secret */
        int r = cfg_set(&staged, key, val);
        if (r == CFG_OK) tx_line("ok set %s", key);
        else tx_line("err set %s %s", key, r == CFG_UNKNOWN ? "unknown key" : "value not allowed");
    }
    else if (!strcmp(s, "discard")) { staged_valid = false; tx_line("ok discard"); }
    else if (!strcmp(s, "save")) {
        if (!staged_valid) { tx_line("ok save nothing changed"); return; }
        if (storage_save_config(&staged)) { saved = staged; saved_valid = true; staged_valid = false; tx_line("ok save restart to apply"); }
        else tx_line("err save card not writable");
    }
    else if (!strcmp(s, "wifi scan")) {
#ifdef CONFIG_LOGGER_V2X
        if (active->car2x) v2x_wifi_scan(); else
#endif
        net_scan();
    }
    else if (!strncmp(s, "time ", 5)) {
        /* the phone's clock: times the rounds of a drive without WLAN */
        long long utc = atoll(s + 5);
        if (utc < 1700000000000LL) tx_line("err time");
        else { storage_add_sync(boot_epoch, dev_ms(), utc); tx_line("ok time"); }
    }
    else if (!strcmp(s, "upload")) {
        tx_line("ok upload started");
#ifdef CONFIG_LOGGER_V2X
        if (active->car2x) v2x_window(60); else
#endif
        net_flush(60);
        send_status();
    }
    else if (!strncmp(s, "ota begin ", 10)) {
        unsigned long size = 0; char sha[80] = "";
        if (sscanf(s + 10, "%lu %79s", &size, sha) != 2) { tx_line("err ota usage: ota begin <size> <sha256>"); return; }
        const char *why = ota_begin(size, sha);
        if (why) tx_line("err ota %s", why);
        else tx_line("ok ota ready %d", OTA_WINDOW);
    }
    else if (!strcmp(s, "ota cancel")) { ota_cancel(); tx_line("ok ota cancel"); }
    else if (!strcmp(s, "reboot")) {
        tx_line("ok reboot");
        reboot_at_us = esp_timer_get_time() + 15000000;
    }
    else if (!strcmp(s, "sniff start")) {
        /* 15-30 ms instead of iOS's usual 30: more frames per second (Apple's accessory guidelines allow it) */
        struct ble_gap_upd_params p = { .itvl_min = 12, .itvl_max = 24, .latency = 0, .supervision_timeout = 400 };
        if (conn != BLE_HS_CONN_HANDLE_NONE) ble_gap_update_params(conn, &p);
        sniff_wanted = true;
        tx_line("ok sniff start");
        if (main_task) xTaskNotifyGive(main_task);
    }
    else if (!strcmp(s, "sniff stop")) { sniff_wanted = false; tx_line("ok sniff stop"); }
    else if (!strncmp(s, "sniff test ", 11)) {
        if (!sniff_wanted) { tx_line("err sniff test only while sniffing"); return; }
        sniff_test = (uint32_t)strtoul(s + 11, NULL, 10);
        tx_line("ok sniff test");
    }
    else tx_line("err unknown command");
}

static void cmd_task(void *arg)
{
    (void)arg;
    static cmd_t c;
    for (;;) {
        if (xQueueReceive(cmd_q, &c, pdMS_TO_TICKS(1000)) == pdTRUE) run_cmd(c.s);
        if (reboot_at_us && esp_timer_get_time() > reboot_at_us) esp_restart();
    }
}

/* ------------------------------------------------------------------ GATT */

static int chr_access(uint16_t ch, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)ch; (void)attr; (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        /* a read of TX is how the app makes the phone pair before it subscribes */
        const char *s = state_name;
        return os_mbuf_append(ctxt->om, s, strlen(s)) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
    }
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    static char w[520];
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
        if (xQueueSend(cmd_q, &one, pdMS_TO_TICKS(200)) != pdTRUE) return BLE_ATT_ERR_PREPARE_QUEUE_FULL;
        if (!nl) break;
    }
    return 0;
}

static int ota_access(uint16_t ch, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)ch; (void)attr; (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    static uint8_t buf[520];
    uint16_t n = 0;
    if (ble_hs_mbuf_to_flat(ctxt->om, buf, sizeof buf, &n)) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    return ota_feed(buf, n) ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

#ifdef CONFIG_LOGGER_V2X
static int v2x_access(uint16_t ch, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)ch; (void)attr; (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) return BLE_ATT_ERR_UNLIKELY;
    /* the address read is protected like the logger's TX: a phone that is not paired pairs here */
    uint8_t a[6] = { 0 }, be[6];
    ble_hs_id_copy_addr(own_addr_type, a, NULL);
    for (int i = 0; i < 6; i++) be[i] = a[5 - i];      /* NimBLE keeps it little endian, the app shows it in order */
    return os_mbuf_append(ctxt->om, be, sizeof be) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
}
#endif

static const struct ble_gatt_svc_def services[] = {
    { .type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &SVC_UUID.u,
      .characteristics = (struct ble_gatt_chr_def[]) {
          { .uuid = &RX_UUID.u, .access_cb = chr_access,
            .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN },
          { .uuid = &TX_UUID.u, .access_cb = chr_access, .val_handle = &tx_handle,
            .flags = BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC | BLE_GATT_CHR_F_READ_AUTHEN },
          { .uuid = &OTA_UUID.u, .access_cb = ota_access,
            .flags = BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN },
          { 0 } } },
    { 0 },
};

#ifdef CONFIG_LOGGER_V2X
static const struct ble_gatt_svc_def v2x_services[] = {
    { .type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &V2X_SVC_UUID.u,
      .characteristics = (struct ble_gatt_chr_def[]) {
          { .uuid = &V2X_STREAM_UUID.u, .access_cb = v2x_access, .val_handle = &v2x_handle, .flags = BLE_GATT_CHR_F_NOTIFY },
          { .uuid = &V2X_MAC_UUID.u, .access_cb = v2x_access,
            .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC | BLE_GATT_CHR_F_READ_AUTHEN },
          { 0 } } },
    { 0 },
};
#endif

/* ------------------------------------------------------------------ GAP */

static int on_gap(struct ble_gap_event *ev, void *arg)
{
    (void)arg;
    struct ble_gap_conn_desc d;
    switch (ev->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (ev->connect.status) { advertise(); break; }
        conn = ev->connect.conn_handle; encrypted = false;
        ESP_LOGI(TAG, "phone connected");
        /* longer packets and the 2 Mbit radio, where the phone has them: the sniffer streams a lot */
        ble_gap_set_data_len(conn, 251, 2120);
        ble_gap_set_prefered_le_phy(conn, BLE_GAP_LE_PHY_2M_MASK | BLE_GAP_LE_PHY_1M_MASK, BLE_GAP_LE_PHY_2M_MASK | BLE_GAP_LE_PHY_1M_MASK, 0);
#ifdef CONFIG_LOGGER_V2X
        if (active->car2x) {
            conn_at_us = esp_timer_get_time();
            sub_at_us = 0;
            v2x_coex_kick();
        }
#endif
        break;
    case BLE_GAP_EVENT_CONN_UPDATE:
        if (ble_gap_conn_find(ev->conn_update.conn_handle, &d) == 0)
            ESP_LOGI(TAG, "conn params: itvl=%.1f ms lat=%u timeout=%u ms (st=%d)",
                     d.conn_itvl * 1.25, d.conn_latency, d.supervision_timeout * 10, ev->conn_update.status);
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "phone gone (reason 0x%x)", ev->disconnect.reason);
        conn = BLE_HS_CONN_HANDLE_NONE; subscribed = false; encrypted = false;
#ifdef CONFIG_LOGGER_V2X
        v2x_subscribed = false;
        conn_at_us = sub_at_us = 0;
        v2x_tx_clear();
        if (active->car2x) v2x_coex_kick();
#endif
        ota_cancel();
        if (running) advertise();
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        if (running && conn == BLE_HS_CONN_HANDLE_NONE) advertise();
        break;
    case BLE_GAP_EVENT_SUBSCRIBE:
        if (ev->subscribe.attr_handle == tx_handle) subscribed = ev->subscribe.cur_notify;
#ifdef CONFIG_LOGGER_V2X
        if (active->car2x) {
            if (ev->subscribe.attr_handle == v2x_handle) v2x_subscribed = ev->subscribe.cur_notify;
            ESP_LOGI(TAG, "subscribe: tx=%d v2x=%d", subscribed, v2x_subscribed);
            if ((subscribed || v2x_subscribed) && !sub_at_us) {
                sub_at_us = esp_timer_get_time();
                /* Ask for a 5 s supervision timeout once pairing/discovery has settled (on connect it collides
                 * with iOS's DLE/PHY/encryption exchange). iOS caps peripheral requests at 6 s. */
                struct ble_gap_upd_params up = { .itvl_min = 0x18, .itvl_max = 0x28, .latency = 0, .supervision_timeout = 500 };
                ble_gap_update_params(ev->subscribe.conn_handle, &up);
            }
            v2x_coex_kick();
        }
#endif
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        encrypted = ev->enc_change.status == 0;
        ESP_LOGI(TAG, "link %s", encrypted ? "encrypted" : "NOT encrypted");
        break;
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        if (ev->passkey.params.action == BLE_SM_IOACT_DISP && esp_timer_get_time() < pair_until_us) {
            struct ble_sm_io io = { .action = BLE_SM_IOACT_DISP, .passkey = (uint32_t)active->ble_pin };
            ble_sm_inject_io(ev->passkey.conn_handle, &io);
            ESP_LOGI(TAG, "pairing: phone asks for the PIN from CONFIG.TXT");
        } else {
            ESP_LOGW(TAG, "pairing refused - only in the first minutes after plugging in");
            ble_gap_terminate(ev->passkey.conn_handle, BLE_ERR_AUTH_FAIL);
        }
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        /* the phone forgot its bond: start over, but only while pairing is open */
        if (esp_timer_get_time() >= pair_until_us) return BLE_GAP_REPEAT_PAIRING_IGNORE;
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
#ifdef CONFIG_LOGGER_V2X
    if (active->car2x) {
        /* the V2X Map app scans for its service: 31 bytes leave 11 for the name next to it */
        r.uuids128 = (ble_uuid128_t *)&V2X_SVC_UUID; r.num_uuids128 = 1; r.uuids128_is_complete = 0;
        if (r.name_len > 11) { r.name_len = 11; r.name_is_complete = 0; }
    }
#endif
    ble_gap_adv_rsp_set_fields(&r);
    /* 152.5 ms normally (Apple accessory guidelines); 30-50 ms with Car2X so phones catch the 500 ms BLE windows */
    struct ble_gap_adv_params p = { .conn_mode = BLE_GAP_CONN_MODE_UND, .disc_mode = BLE_GAP_DISC_MODE_GEN,
                                    .itvl_min = 244, .itvl_max = 244 };
#ifdef CONFIG_LOGGER_V2X
    if (active->car2x) { p.itvl_min = 0x30; p.itvl_max = 0x50; }
#endif
    int rc = ble_gap_adv_start(own_addr_type, NULL, BLE_HS_FOREVER, &p, on_gap, NULL);
    if (rc && rc != BLE_HS_EALREADY) ESP_LOGE(TAG, "advertising did not start (%d)", rc);
}

/* Tell bonded phones (especially iOS) to drop their cached GATT table when car2x toggles
 * between off (1 service) and on (2 services). */
static void check_gatt_changed(void)
{
    uint8_t cur_v = 1;
#ifdef CONFIG_LOGGER_V2X
    if (active->car2x) cur_v = 2;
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
    ble_hs_id_infer_auto(0, &own_addr_type);
    check_gatt_changed();
    advertise();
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
    if (running) return;
    active = c;
    boot_epoch = epoch;
    main_task = xTaskGetCurrentTaskHandle();
    pair_until_us = pair_window_s < 0 ? INT64_MAX : esp_timer_get_time() + (int64_t)pair_window_s * 1000000;
    if (!tx_mtx) tx_mtx = xSemaphoreCreateMutex();
    if (!cmd_q) {
        cmd_q = xQueueCreate(CMD_QUEUE, sizeof(cmd_t));
        xTaskCreate(cmd_task, "blecmd", 6144, NULL, 3, NULL);
    }
#ifdef CONFIG_LOGGER_V2X
    if (c->car2x) {
        if (!v2x_tx_q) v2x_tx_q = xQueueCreate(16, sizeof(v2x_q_t *));
        esp_coex_preference_set(ESP_COEX_PREFER_BT);
    }
#endif
    if (nimble_port_init() != ESP_OK) { ESP_LOGE(TAG, "NimBLE did not start"); return; }
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_DISPLAY_ONLY;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    if (ble_gatts_count_cfg(services) || ble_gatts_add_svcs(services)) { ESP_LOGE(TAG, "GATT table"); return; }
#ifdef CONFIG_LOGGER_V2X
    if (c->car2x && (ble_gatts_count_cfg(v2x_services) || ble_gatts_add_svcs(v2x_services))) { ESP_LOGE(TAG, "V2X GATT table"); return; }
#endif
    ble_svc_gap_device_name_set(c->ble_name);
    ble_store_config_init();
    running = true;
    nimble_port_freertos_init(host_task);
    ESP_LOGI(TAG, "advertising as \"%s\"%s", c->ble_name, pair_window_s ? ", pairing open" : "");
}

void ble_stop(void)
{
    if (!running) return;
    running = false;
    if (conn != BLE_HS_CONN_HANDLE_NONE) { ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM); vTaskDelay(pdMS_TO_TICKS(100)); }
    ble_gap_adv_stop();
    if (nimble_port_stop() == 0) nimble_port_deinit();
    conn = BLE_HS_CONN_HANDLE_NONE; subscribed = false;
#ifdef CONFIG_LOGGER_V2X
    v2x_subscribed = false;
    conn_at_us = sub_at_us = 0;
    v2x_tx_clear();
    v2x_coex_kick();
#endif
}

bool ble_connected(void) { return running && conn != BLE_HS_CONN_HANDLE_NONE; }

bool ble_reboot_pending(void) { return reboot_at_us != 0; }

bool ble_sniff_wanted(void) { return sniff_wanted; }

void ble_sniff_off(const char *why)
{
    sniff_wanted = false;
    tx_line("sniff off %s", why);
}

uint32_t ble_sniff_test_frames(void) { uint32_t n = sniff_test; sniff_test = 0; return n; }

void ble_stream(const char *p, size_t n)
{
    if (!subscribed) return;
    xSemaphoreTake(tx_mtx, portMAX_DELAY);
    tx_raw(p, n, 10);
    xSemaphoreGive(tx_mtx);
}

size_t ble_stream_chunk(void)
{
    uint16_t c = conn;
    size_t mtu = c != BLE_HS_CONN_HANDLE_NONE ? ble_att_mtu(c) : 0;
    return mtu > 23 ? mtu - 3 : 20;
}

void ble_state_name(char *out, size_t cap) { strlcpy(out, state_name, cap); }

void ble_state(const char *state, double vbat)
{
    vbat_last = vbat;
    bool changed = strcmp(state, state_name) != 0;
    strlcpy(state_name, state, sizeof state_name);
    if (changed && running) send_status();
}

void ble_session(int64_t trip_start_ms, int64_t charge_start_ms)
{
    bool changed = trip_start_ms != trip_ms || charge_start_ms != charge_ms;
    trip_ms = trip_start_ms; charge_ms = charge_start_ms;
    if (changed && running) send_status();
}

void ble_send_round(const char *stored)
{
    if (!stored[0] || stored[1] != ' ') return;
    const char *word = stored[0] == 'S' ? "live" : stored[0] == 'T' ? "trip" : stored[0] == 'C' ? "charge" : NULL;
    if (!word) return;
    if (stored[0] != 'S') keep_summary(boot_epoch, stored);
    if (!running) return;
    if (stored[0] == 'S') {
        rounds++;
        xSemaphoreTake(tx_mtx, portMAX_DELAY);
        snprintf(last_round, sizeof last_round, "live %s", stored + 2);
        xSemaphoreGive(tx_mtx);
    }
    tx_line("%s %s", word, stored + 2);
    if (stored[0] == 'S') send_status();
}

#ifdef CONFIG_LOGGER_V2X
int ble_v2x_state(void)
{
    if (!running) return BLE_V2X_OFF;
    if (conn == BLE_HS_CONN_HANDLE_NONE) return BLE_V2X_DISC;
    if (ota_running() || sniff_wanted) return BLE_V2X_HOLD;
    int64_t now = esp_timer_get_time();
    /* Keep the radio on BLE right after connect so pairing (PIN entry), service discovery,
     * subscription, the 5 s supervision-timeout update, and the initial hello/time burst finish
     * cleanly. Capped at 25 s if a client never subscribes so Car2X can never stay paused forever. */
    bool sub = subscribed || v2x_subscribed;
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
    uint16_t c = conn;
    if (!v2x_subscribed || !encrypted || c == BLE_HS_CONN_HANDLE_NONE || !v2x_tx_q) return true;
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
        uint16_t c = conn;
        if (!v2x_subscribed || !encrypted || c == BLE_HS_CONN_HANDLE_NONE) { free(f); continue; }
        size_t chunk = ble_att_mtu(c);
        chunk = chunk > 23 ? chunk - 3 : 20;
        bool ok = true;
        for (size_t o = 0; o < f->len; o += chunk) {
            size_t k = f->len - o < chunk ? f->len - o : chunk;
            int rc = BLE_HS_ENOMEM;
            while (esp_timer_get_time() < deadline && conn == c && v2x_subscribed) {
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
