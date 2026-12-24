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
bool storage_durable(void);                  /* card or flash buffer: waiting lines survive a sleep */
bool storage_save_config(const cfg_t *c);    /* CONFIG.TXT rewritten, comments kept */
void storage_set_epoch(uint32_t epoch);
bool storage_append(const char *line);        /* one stored line, without newline */
void storage_rotate(void);                    /* close the current file so that it can be uploaded */
bool storage_pending(void);                   /* closed files waiting for upload */
int storage_fill_pct(void);                   /* how full the flash buffer is with waiting lines; card: 0, RAM only: 100 */
void storage_add_sync(uint32_t epoch, int64_t dev, int64_t utc);
/* Uploads closed files through `post` (line protocol, length) -> true on success. Returns false if a post failed. */
typedef bool (*post_fn)(const char *body, size_t len, void *ctx);
bool storage_upload(const cfg_t *c, post_fn post, void *ctx);
/* Before an update: the flash buffer lets go of the other app slot. NULL = free, else why it cannot yet */
const char *storage_release_ota_slot(void);

/* ---- net.c */
void net_start(const cfg_t *c, uint32_t epoch);
/* Ask for an upload attempt now and wait for it to finish (or for the timeout). */
void net_flush(int timeout_s);
void net_flush_road(void);                    /* net_flush(0) for a window on the road: 2.4 GHz only, no 20 s 5 GHz scan */
bool net_flush_done(void);                    /* the last net_flush request has been handled */
bool net_release(void);                       /* net_hold(true) without waiting: true once the WLAN is off */
void net_stop(void);
void net_scan(void);                             /* the networks in sight go to the app ("wifi ..." lines) */
const char *net_problem(void);                   /* why the last WiFi attempt failed, "" after a success */
/* connected network ("" if none), device time of the last complete upload and of the last report jolt took (-1: none yet) */
void net_status(char *ssid, size_t cap, int64_t *last_upload_ms, int64_t *last_jolt_ms);
/* the newest point for jolt's live view; sent by the network task while a WLAN is up */
void net_report(const sample_t *x, bool charging);
/* true: the WLAN lets go of the radio (Car2X has it) and makes no attempt until released */
void net_hold(bool hold);

/* ---- ble.c: the app's link, text lines both ways (protocol: ../7_ios_app/PROTOCOL.md) */
/* pair_window_s: how long a new phone may pair from now; -1 = always (bench), 0 = bonded phones only */
void ble_start(cfg_t *c, int pair_window_s, uint32_t epoch);   /* epoch: power-on counter, see app_main.c */
void ble_stop(void);
bool ble_connected(void);
bool ble_reboot_pending(void);                   /* the app asked for a restart: close what is open, then restart */
void ble_state(const char *state, double vbat);   /* what the logger does now: boot setup active quiet sleep bench */
void ble_session(int64_t trip_start_ms, int64_t charge_start_ms);   /* running trip/charge (dev_ms), -1: none; the status shows it */
void ble_keep(uint32_t epoch, const char *stored);   /* a summary from an earlier power-on, for the app's next connect */
void ble_send_round(const char *stored);          /* a stored line "S|T|C <dev_ms> <fields>" goes to the app too; T and C are kept for later */
void ble_say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   /* one message line to the app */
void ble_state_name(char *out, size_t cap);      /* the state last set with ble_state() */
bool ble_sniff_wanted(void);                     /* the app wants the CAN traffic of another tester */
void ble_sniff_off(const char *why);             /* sniffing ends without the app asking: tell it why */
uint32_t ble_sniff_test_frames(void);            /* made-up frames the app asked for (bench test), once */
void ble_stream(const char *p, size_t n);        /* raw lines to the app, waits while Bluetooth is busy */
size_t ble_stream_chunk(void);                   /* bytes in one notification */

/* ---- sniff_ble.c: listen-only, every frame to the app; returns when the app stops it, is gone 5 minutes,
 * or the car sleeps 10 minutes (pin 16 between 6 V and v_off) */
void sniff_ble(double v_off);

/* ---- ota.c: firmware update from the app */
#define OTA_WINDOW 8192                    /* bytes the phone may send beyond the last acknowledgement */
const char *ota_begin(size_t size, const char *sha256_hex);   /* NULL = started, else the reason */
bool ota_feed(const uint8_t *data, size_t n);
void ota_cancel(void);
bool ota_running(void);
void ota_confirm(void);                    /* a freshly updated image came up with storage, network and BLE: keep it */

#ifdef CONFIG_LOGGER_V2X              /* v2x_radio.c: Car2X */
void v2x_radio_start(void);
void v2x_radio_stop(void);                 /* the radio back to the WLAN */
void v2x_car(double lat, double lon, double kmh);   /* the car as OBD sees it, NAN if unknown: finds the own car's messages */
int64_t v2x_window(int timeout_s);         /* radio to the WLAN for an upload, then back if it was on; ms it took */
void v2x_window_begin(bool road);          /* the same without waiting: Car2X pauses, the caller goes on reading OBD */
bool v2x_window_poll(void);                /* call every round: closes the window when the attempt is over; true while open */
void v2x_wifi_scan(void);                  /* pause Car2X for an app-requested WiFi scan, then resume if it was on */
size_t v2x_round_fields(char *line, size_t cap, size_t n);
void v2x_coex_kick(void);                  /* BLE state changed: wake the Car2X/BLE radio scheduler at once */
enum { BLE_V2X_OFF = 0, BLE_V2X_DISC, BLE_V2X_HOLD, BLE_V2X_CONN };
int ble_v2x_state(void);                   /* what BLE needs of the shared RF transceiver right now */
bool ble_v2x_busy(void);                   /* BLE still has queued Car2X frames or an active text reply */
bool ble_v2x_frame(int64_t dev_ms, const uint8_t *b, size_t n);   /* queue for the BLE window; false: dropped */
uint32_t ble_v2x_drain(int max_ms);        /* send queued Car2X frames while BLE owns the radio; returns drops */
#ifdef CONFIG_LOGGER_V2X_CAPTURE
void v2x_bench(bool (*car)(void));         /* desk test without a car; car(): a car answered and was read */
#endif
#endif

#ifdef CONFIG_LOGGER_CAN_SNIFF         /* sniff.c: listen-only capture with a control panel on the chip's own WLAN */
void sniff_main(void) __attribute__((noreturn));
#endif

#ifdef CONFIG_LOGGER_CAN_TEST          /* webtest.c: status page on the chip's own WLAN */
void web_start(void);
void web_log(const char *fmt, ...);
void web_round(unsigned n, int ok, int neg, int none);
#endif
