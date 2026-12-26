/* What net.c (task and API), wifi.c, influx.c and jolt_report.c share. */
#pragma once
#include <stddef.h>
#include "freertos/FreeRTOS.h"
#include "logger.h"

/* ---- net.c */
extern const cfg_t *net_cfg;
extern volatile bool net_stopping, net_held;
bool net_phone_go(void);                        /* false: the net task is wanted elsewhere, give the phone's request up */

/* ---- wifi.c */
#define KEEPALIVE_MS 15000
void net_wifi_init(void);
void wifi_off(void);
bool wifi_is_up(void);                          /* the radio is started */
bool wifi_has_ip(void);
const char *wifi_ssid_now(void);                /* "" if none */
bool connect_known(bool road);
void scan_report(void);
void wifi_keepalive(void);

/* ---- influx.c */
extern uint32_t net_epoch;
extern int64_t net_last_ok_ms;                  /* last complete upload, -1: none */
int http_do(const char *url, bool is_post, const char *body, size_t len, const char *auth, const char *ctype);
void run_once(bool road);
bool run_phone(void);                           /* the upload through the phone; true: all is out */

/* ---- jolt_report.c */
extern int64_t net_last_report_ms;              /* last report jolt took, -1: none */
bool jolt_on(void);                             /* over the WLAN, with the logger's token */
bool jolt_by_phone(void);                       /* the app sends the reports, with its own */
void report_once(void);
void report_due(void);                          /* report_once() if jolt_every_s is over */
