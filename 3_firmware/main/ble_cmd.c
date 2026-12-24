/* The command lines from the app (protocol: ../../7_ios_app/PROTOCOL.md): queue, task and one handler each. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ble_priv.h"

static const char *TAG = "ble";

QueueHandle_t ble_cmd_q;
static cfg_t staged;                   /* what the app has set since; saved with "save" */
static bool staged_valid;
static cfg_t saved;                    /* saved since boot, applies after the restart: the app shows this, not active */
static bool saved_valid;
static volatile int64_t reboot_at_us;  /* the app asked for a restart; the main loop does it, this is the fallback */
static volatile bool sniff_wanted;     /* the app asked to listen to another tester (sniff_ble.c) */
static volatile bool dtc_wanted;       /* fault codes asked for; only the main task may use CAN */
static volatile uint32_t sniff_test;   /* made-up frames asked for, to measure the Bluetooth path on the bench */

static const char *type_name(cf_type_t t) { return t == CF_STR ? "str" : t == CF_INT ? "int" : "real"; }

static void send_config(void)
{
    const cfg_t *c = staged_valid ? &staged : saved_valid ? &saved : ble_link.active;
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

/* ------------------------------------------------------------------ commands */

static void cmd_hello(char *arg)
{
    (void)arg;
    tx_line("hello %s %s", esp_app_get_description()->version, ble_link.active->ble_name);
    ble_send_status();
    ble_send_last_round();
    ble_replay_summaries();
}

static void cmd_status(char *arg) { (void)arg; ble_send_status(); }

static void cmd_config(char *arg) { (void)arg; send_config(); }

static void cmd_set(char *arg)
{
    char *eq = strchr(arg, '=');
    if (!eq) { tx_line("err set missing '='"); return; }
    *eq = 0;
    const char *key = arg, *val = eq + 1;
    const cfg_field_t *f = cfg_find(key);
    if (!staged_valid) { staged = saved_valid ? saved : *ble_link.active; staged_valid = true; }
    if (f && f->secret && !strcmp(val, "***")) { tx_line("ok set %s", key); return; }   /* unchanged secret */
    int r = cfg_set(&staged, key, val);
    if (r == CFG_OK) tx_line("ok set %s", key);
    else tx_line("err set %s %s", key, r == CFG_UNKNOWN ? "unknown key" : "value not allowed");
}

static void cmd_discard(char *arg) { (void)arg; staged_valid = false; tx_line("ok discard"); }

static void cmd_save(char *arg)
{
    (void)arg;
    if (!staged_valid) { tx_line("ok save nothing changed"); return; }
    if (storage_save_config(&staged)) { saved = staged; saved_valid = true; staged_valid = false; tx_line("ok save restart to apply"); }
    else tx_line("err save card not writable or too little memory, try again");
}

static void cmd_wifi_scan(char *arg)
{
    (void)arg;
    if (v2x_on(ble_link.active)) v2x_wifi_scan();
    else net_scan();
}

static void cmd_time(char *arg)
{
    /* the phone's clock: times the rounds of a drive without WLAN */
    long long utc = atoll(arg);
    if (utc < 1700000000000LL) tx_line("err time");
    else { storage_add_sync(ble_link.boot_epoch, dev_ms(), utc); tx_line("ok time"); }
}

static void cmd_upload(char *arg)
{
    (void)arg;
    tx_line("ok upload started");
    if (v2x_on(ble_link.active)) v2x_window(60);
    else net_flush(60);
    ble_send_status();
}

static void cmd_ota_begin(char *arg)
{
    unsigned long size = 0; char sha[80] = "";
    if (sscanf(arg, "%lu %79s", &size, sha) != 2) { tx_line("err ota usage: ota begin <size> <sha256>"); return; }
    const char *why = ota_begin(size, sha);
    if (why) tx_line("err ota %s", why);
    else tx_line("ok ota ready %d", OTA_WINDOW);
}

static void cmd_ota_cancel(char *arg) { (void)arg; ota_cancel(); tx_line("ok ota cancel"); }

static void cmd_reboot(char *arg)
{
    (void)arg;
    tx_line("ok reboot");
    reboot_at_us = esp_timer_get_time() + 15000000;
    if (ble_link.main_task) xTaskNotifyGive(ble_link.main_task);        /* it closes what is open; the 15 s are the fallback */
}

static void cmd_sniff_start(char *arg)
{
    (void)arg;
    /* 15-30 ms instead of iOS's usual 30: more frames per second (Apple's accessory guidelines allow it) */
    struct ble_gap_upd_params p = { .itvl_min = 12, .itvl_max = 24, .latency = 0, .supervision_timeout = 400 };
    if (ble_link.conn != BLE_HS_CONN_HANDLE_NONE) ble_gap_update_params(ble_link.conn, &p);
    sniff_wanted = true;
    tx_line("ok sniff start");
    if (ble_link.main_task) xTaskNotifyGive(ble_link.main_task);
}

static void cmd_sniff_stop(char *arg) { (void)arg; sniff_wanted = false; tx_line("ok sniff stop"); }

static void cmd_sniff_test(char *arg)
{
    if (!sniff_wanted) { tx_line("err sniff test only while sniffing"); return; }
    sniff_test = (uint32_t)strtoul(arg, NULL, 10);
    tx_line("ok sniff test");
}

static void cmd_dtc(char *arg)
{
    (void)arg;
    if (sniff_wanted || ota_running() || reboot_at_us) { tx_line("err dtc busy"); return; }
    char state[16];
    ble_state_name(state, sizeof state);
    if (strcmp(state, "active") && strcmp(state, "usb") && strcmp(state, "quiet")) { tx_line("err dtc car not reachable"); return; }
    /* Set before anything that blocks: the main task (lower priority, one core) cannot leave the state in
     * between, and drops the request on every way out. */
    dtc_wanted = true;
    if (ble_link.main_task) xTaskNotifyGive(ble_link.main_task);
    tx_line("ok dtc start");
}

/* takes_arg: the name is a prefix (it ends in a space) and the handler gets what follows it */
static const struct { const char *name; bool takes_arg; void (*run)(char *arg); } commands[] = {
    { "hello",       false, cmd_hello },
    { "status",      false, cmd_status },
    { "dtc",         false, cmd_dtc },
    { "config",      false, cmd_config },
    { "set ",        true,  cmd_set },
    { "discard",     false, cmd_discard },
    { "save",        false, cmd_save },
    { "wifi scan",   false, cmd_wifi_scan },
    { "time ",       true,  cmd_time },
    { "upload",      false, cmd_upload },
    { "ota begin ",  true,  cmd_ota_begin },
    { "ota cancel",  false, cmd_ota_cancel },
    { "reboot",      false, cmd_reboot },
    { "sniff start", false, cmd_sniff_start },
    { "sniff stop",  false, cmd_sniff_stop },
    { "sniff test ", true,  cmd_sniff_test },
};

static void run_cmd(char *s)
{
    size_t l = strlen(s);
    bool set = !strncmp(s, "set ", 4);                         /* a password or network name may end in a blank */
    while (l && (s[l - 1] == '\r' || s[l - 1] == '\n' || (s[l - 1] == ' ' && !set))) s[--l] = 0;
    if (!l) return;
    ESP_LOGI(TAG, "cmd: %.*s", (int)strcspn(s, "="), s);       /* never the value: it may be a password */
    for (size_t i = 0; i < sizeof commands / sizeof commands[0]; i++) {
        size_t n = strlen(commands[i].name);
        if (commands[i].takes_arg ? !strncmp(s, commands[i].name, n) : !strcmp(s, commands[i].name)) { commands[i].run(s + n); return; }
    }
    tx_line("err unknown command");
}

static void cmd_task(void *arg)
{
    (void)arg;
    static cmd_t c;
    for (;;) {
        if (xQueueReceive(ble_cmd_q, &c, pdMS_TO_TICKS(1000)) == pdTRUE) run_cmd(c.s);
        else ble_adv_check();
        if (reboot_at_us && esp_timer_get_time() > reboot_at_us) esp_restart();
    }
}

void ble_cmd_init(void)
{
    if (!ble_cmd_q) {
        ble_cmd_q = xQueueCreate(CMD_QUEUE, sizeof(cmd_t));
        xTaskCreate(cmd_task, "blecmd", 6144, NULL, 3, NULL);
    }
}

bool ble_reboot_pending(void) { return reboot_at_us != 0; }

bool ble_sniff_wanted(void) { return sniff_wanted; }

bool ble_dtc_take(void)
{
    if (!dtc_wanted) return false;       /* never write false over a request that just came in */
    dtc_wanted = false;
    return true;
}

void ble_dtc_drop(void) { if (ble_dtc_take()) tx_line("err dtc car not reachable"); }

void ble_sniff_off(const char *why)
{
    sniff_wanted = false;
    tx_line("sniff off %s", why);
}

uint32_t ble_sniff_test_frames(void) { uint32_t n = sniff_test; sniff_test = 0; return n; }
