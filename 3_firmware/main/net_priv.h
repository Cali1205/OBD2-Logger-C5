/* What net.c (task and API), wifi.c, influx.c and jolt_report.c share. */
#pragma once
#include <stddef.h>
#include "freertos/FreeRTOS.h"
#include "logger.h"

/* ---- net.c */
extern const cfg_t *net_cfg;
extern volatile bool net_stopping, net_held;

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

/* ---- jolt_report.c */
extern int64_t net_last_report_ms;              /* last report jolt took, -1: none */
bool jolt_on(void);
void report_once(void);
