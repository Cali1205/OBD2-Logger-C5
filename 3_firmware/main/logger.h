#pragma once
#include "sdkconfig.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "core.h"

/* ---- power.c */
void power_init(void);
double vbat_read(void);                       /* volts at OBD pin 16 */
int64_t dev_ms(void);                         /* device clock: runs through deep sleep, starts at 0 after power loss */
void deep_sleep_s(int seconds) __attribute__((noreturn));

/* ---- led.c */
void led_init(void);
void led_rgb(uint8_t r, uint8_t g, uint8_t b);

/* ---- can_bus.c */
bool can_start(void);
void can_stop(void);
bool can_present(void);                       /* a powered transceiver is there (the bus may still be silent) */
enum { Q_OK = 0, Q_NO_ANSWER = -1, Q_NEGATIVE = -2, Q_TX_FAILED = -3 };
/* One request, one complete response (ISO-TP reassembled, "response pending" waited out).
 * On Q_OK *payload points behind the acknowledgement inside an internal buffer. */
int can_query(const pf_addr_t *a, const uint8_t req[3], uint8_t pad, const uint8_t **payload, size_t *plen);

/* ---- storage.c */
bool storage_mount(void);
void storage_unmount(void);
bool storage_load_config(cfg_t *c);
bool storage_has_card(void);
bool storage_save_config(const cfg_t *c);    /* CONFIG.TXT rewritten, comments kept */
void storage_set_epoch(uint32_t epoch);
bool storage_append(const char *line);        /* one stored line, without newline */
void storage_rotate(void);                    /* close the current file so that it can be uploaded */
bool storage_pending(void);                   /* closed files waiting for upload */
void storage_add_sync(uint32_t epoch, int64_t dev, int64_t utc);
/* Uploads closed files through `post` (line protocol, length) -> true on success. Returns false if a post failed. */
typedef bool (*post_fn)(const char *body, size_t len, void *ctx);
bool storage_upload(const cfg_t *c, post_fn post, void *ctx);

/* ---- net.c */
void net_start(const cfg_t *c, uint32_t epoch);
/* Ask for an upload attempt now and wait for it to finish (or for the timeout). */
void net_flush(int timeout_s);
void net_stop(void);
/* connected network ("" if none), device time of the last complete upload and of the last report jolt took (-1: none yet) */
void net_status(char *ssid, size_t cap, int64_t *last_upload_ms, int64_t *last_jolt_ms);
/* the newest point for jolt's live view; sent by the network task while a WLAN is up */
void net_report(const sample_t *x, bool charging);

/* ---- ble.c: the app's link, text lines both ways (protocol: ../7_ios_app/PROTOCOL.md) */
/* pair_window_s: how long a new phone may pair from now; -1 = always (bench), 0 = bonded phones only */
void ble_start(cfg_t *c, int pair_window_s);
void ble_stop(void);
bool ble_connected(void);
bool ble_reboot_pending(void);                   /* the app asked for a restart: close what is open, then restart */
void ble_state(const char *state, double vbat);   /* what the logger does now: boot setup active quiet sleep bench */
void ble_send_round(const char *stored);          /* a stored line "S|T|C <dev_ms> <fields>" goes to the app too */
void ble_say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   /* one message line to the app */

/* ---- ota.c: firmware update from the app */
#define OTA_WINDOW 8192                    /* bytes the phone may send beyond the last acknowledgement */
const char *ota_begin(size_t size, const char *sha256_hex);   /* NULL = started, else the reason */
bool ota_feed(const uint8_t *data, size_t n);
void ota_cancel(void);
bool ota_running(void);
void ota_confirm(void);                    /* a freshly updated image made it to app_main: keep it */

/* ---- sniff.c: listen-only capture with a control panel on the chip's own WLAN */
bool sniff_request(void);                  /* the app asked for it: the next start is a sniffer start */
bool sniff_requested(void);                /* true once after sniff_request(); any later start is the logger again */
/* v_off > 0: on the car's supply and below v_off (car asleep) for 10 minutes, restart as the logger */
void sniff_main(double v_off) __attribute__((noreturn));

#ifdef CONFIG_LOGGER_CAN_TEST          /* webtest.c: status page on the chip's own WLAN */
void web_start(void);
void web_log(const char *fmt, ...);
void web_round(unsigned n, int ok, int neg, int none);
#endif
