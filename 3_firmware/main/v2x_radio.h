/* Car2X: the public API of v2x_*.c and ble_v2x.c, part of logger.h. Without CONFIG_LOGGER_V2X the calls
 * from the shared code do nothing. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "sdkconfig.h"
#include "core.h"

#ifdef CONFIG_LOGGER_V2X
static inline bool v2x_on(const cfg_t *c) { return c->car2x; }     /* built in and switched on */
void v2x_radio_start(void);
void v2x_radio_stop(void);                 /* the radio back to the WLAN */
void v2x_car(double lat, double lon, double kmh);   /* the car as OBD sees it, NAN if unknown: finds the own car's messages */
void v2x_park(double lat, double lon);     /* the car stands here, off and no longer asked: from now on listen for it being driven off */
bool v2x_driven_off(void);
void v2x_window(int timeout_s);            /* radio to the WLAN for an upload, then back if it was on */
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
void v2x_cap_stop(void);                   /* an update takes the slot the capture is in */
#endif
#else
static inline bool v2x_on(const cfg_t *c) { (void)c; return false; }
static inline void v2x_radio_start(void) {}
static inline void v2x_radio_stop(void) {}
static inline void v2x_car(double lat, double lon, double kmh) { (void)lat; (void)lon; (void)kmh; }
static inline void v2x_park(double lat, double lon) { (void)lat; (void)lon; }
static inline bool v2x_driven_off(void) { return false; }
static inline void v2x_window(int timeout_s) { (void)timeout_s; }
static inline void v2x_window_begin(bool road) { (void)road; }
static inline bool v2x_window_poll(void) { return false; }
static inline void v2x_wifi_scan(void) {}
static inline size_t v2x_round_fields(char *line, size_t cap, size_t n) { (void)line; (void)cap; return n; }
#endif
