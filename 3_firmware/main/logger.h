#pragma once
#include "sdkconfig.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "core.h"

#define VBAT_NO_SUPPLY 6.0          /* pin 16 below this: no car there, the logger is on USB */
#define TIME_REF_EVERY_MS 600000    /* one clock reference per ten minutes is plenty */

/* ---- power.c */
void power_init(void);
double vbat_read(void);                       /* volts at OBD pin 16 */
int64_t dev_ms(void);                         /* device clock: runs through deep sleep, starts at 0 after power loss */
void deep_sleep_s(int seconds) __attribute__((noreturn));

/* ---- led.c */
void led_init(void);
void led_rgb(uint8_t r, uint8_t g, uint8_t b);

/* ---- can_bus.c */
bool can_start(uint8_t pad);                  /* pad: fills up request frames */
void can_stop(void);
bool can_present(void);                       /* a powered transceiver is there (the bus may still be silent) */
/* An ask_fn (core.h): ISO-TP reassembled, "response pending" waited out. *payload points into an internal buffer. */
int can_query(const pf_addr_t *a, const uint8_t *req, uint8_t n, const uint8_t **payload, size_t *plen);

/* ---- storage.c: card or no card (sdlog.c, flashbuf.c); sd_card.c mounts, cfg_store.c keeps the settings */
bool storage_mount(void);
void storage_unmount(void);
bool storage_load_config(cfg_t *c);
bool storage_has_card(void);
bool storage_durable(void);                  /* card or flash buffer: waiting lines survive a sleep */
bool storage_save_config(const cfg_t *c);    /* CONFIG.TXT rewritten, comments kept */
void storage_set_epoch(uint32_t epoch);
#define REC_MAX 3000                          /* a stored line with its zero; a full round is about 2 kB, 2.5 kB at the very most */
bool storage_append(const char *line);        /* one stored line, without newline */
void storage_rotate(void);                    /* close the current file so that it can be uploaded */
bool storage_pending(void);                   /* closed files waiting for upload */
int storage_fill_pct(void);                   /* how full the flash buffer is with waiting lines; card: 0, RAM only: 100 */
void storage_add_sync(uint32_t epoch, int64_t dev, int64_t utc);
int64_t storage_utc_offset(void);             /* UTC ms - device ms from the latest sync of this power-on, 0: none */
uint32_t storage_lost(void);                  /* stored lines lost since the start */
/* Uploads closed files through `post` (line protocol, length) -> true on success. Returns false if a post failed. */
typedef bool (*post_fn)(const char *body, size_t len, void *ctx);
bool storage_upload(const cfg_t *c, post_fn post, void *ctx);
/* Before an update: the flash buffer lets go of the other app slot. NULL = free, else why it cannot yet */
const char *storage_release_ota_slot(void);

/* ---- net.c (task and API), wifi.c, influx.c (upload), jolt_report.c (live report) */
void net_start(const cfg_t *c, uint32_t epoch);
/* Ask for an upload attempt now and wait for it to finish (or for the timeout). */
void net_flush(int timeout_s);
void net_flush_road(void);                    /* net_flush(0) for a window on the road: 2.4 GHz only, no 20 s 5 GHz scan */
bool net_flush_done(void);                    /* the last net_flush request has been handled */
uint32_t net_batches(void);                   /* batches the server has taken since the start */
bool net_release(void);                       /* net_hold(true) without waiting: true once the WLAN is off */
void net_stop(void);
void net_scan(void);                             /* the networks in sight go to the app ("wifi ..." lines) */
const char *net_problem(void);                   /* why the last WiFi attempt failed, "" after a success */
const char *net_upload_error(void);              /* why the last upload failed, "" after a success */
/* connected network ("" if none), device time of the last complete upload and of the last report jolt took (-1: none yet) */
void net_status(char *ssid, size_t cap, int64_t *last_upload_ms, int64_t *last_jolt_ms);
/* the newest point for jolt's live view; sent by the network task while a WLAN is up */
void net_report(const sample_t *x, bool charging);
/* true: the WLAN lets go of the radio (Car2X has it) and makes no attempt until released */
void net_hold(bool hold);

/* ---- ble_tx.c: requests the app sends for the logger while the car is read (PROTOCOL.md, "Upload through the phone") */
#define RELAY_INFLUX 1
#define RELAY_JOLT 2
int ble_relay(void);                             /* the servers the app serves right now, 0: none */
/* One request to a server of ble_relay(), then its answer. false: no answer in 20 s, or given up because go()
 * says so or the app no longer serves it. */
bool ble_up(int server, const char *url, const char *body, size_t len, bool (*go)(void), int *status, char *answer, size_t cap);

/* ---- ble_gatt.c, ble_tx.c, ble_cmd.c, ble_v2x.c: the app's link, text lines both ways (protocol: ../7_ios_app/PROTOCOL.md) */
/* pair_window_s: how long a new phone may pair from now; -1 = always (bench), 0 = bonded phones only */
void ble_start(cfg_t *c, int pair_window_s, uint32_t epoch);   /* epoch: power-on counter, see app_main.c */
void ble_stop(void);
bool ble_connected(void);
bool ble_reboot_pending(void);                   /* the app asked for a restart: close what is open, then restart */
bool ble_dtc_take(void);                         /* the app asked for the fault codes, once */
void ble_dtc_drop(void);                         /* a pending request is answered "car not reachable" */
void ble_state(const char *state, double vbat);   /* what the logger does now: boot setup active usb quiet sleep bench sniff */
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

/* ---- obd_round.c */
/* One round of requests (counted from 0 for every drive): stores and sends the line, fills x; returns how many were answered. */
int read_round(const cfg_t *c, uint32_t round, sample_t *x);
void car_clock(uint32_t epoch);                   /* the car's clock as a time reference */
void read_faults(void);                           /* fault codes of all control units to the app; CAN must be up */

/* ---- trips.c */
void sessions_feed(sess_t *s, const sample_t *x);          /* summaries that are done go to storage and the app */
void keep_open(const sess_t *s, uint32_t epoch, bool now); /* the running one into NVS, at most every 30 s unless now; NULL: nothing runs */
void close_left_open(void);                                /* at the start: what a lost supply interrupted */
void close_sessions(sess_t *s, uint32_t epoch);

/* ---- v2x_radio.c, v2x_window.c, v2x_capture.c: Car2X */
#include "v2x_radio.h"

#ifdef CONFIG_LOGGER_CAN_SNIFF         /* sniff.c: listen-only capture with a control panel on the chip's own WLAN */
void sniff_main(void) __attribute__((noreturn));
#endif

/* ---- webtest.c: the CAN test build, status page on the chip's own WLAN */
#ifdef CONFIG_LOGGER_CAN_TEST
void can_test(const cfg_t *c);                 /* never returns */
#endif
