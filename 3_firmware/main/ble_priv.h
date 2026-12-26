/* What the ble*.c files share: the link to the phone (owned by ble_gatt.c) and the calls between them. */
#pragma once
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "host/ble_hs.h"
#include "logger.h"

typedef struct {
    cfg_t *active;                  /* the settings the logger runs with */
    uint16_t conn, tx_handle;
    volatile bool subscribed, running;
    uint8_t own_addr_type;
    int64_t pair_until_us;          /* INT64_MAX = always (bench), 0 = never */
    TaskHandle_t main_task;         /* woken when the app wants something of the main loop */
    uint32_t boot_epoch;            /* the device clock restarts with every power-on: kept summaries name theirs */
    volatile int relay;             /* RELAY_*: what the app said it serves, for this connection */
} ble_link_t;
extern ble_link_t ble_link;

/* ---- ble_gatt.c */
void ble_adv_check(void);                       /* advertises again if it stopped */

/* ---- ble_tx.c */
void ble_tx_setup(void);
bool ble_secured(uint16_t c);
size_t ble_chunk(uint16_t c);                   /* bytes in one notification */
void ble_send_status(void);
void ble_send_last_round(void);
void ble_replay_summaries(void);
bool ble_car_read(void);                        /* state "active" or "usb" */
void ble_up_answer(const char *arg);            /* "<id> <status> <answer>" from the app */

/* ---- ble_cmd.c */
#define CMD_MAX 260                       /* one command line; the longest real one is about 150 */
#define CMD_QUEUE 16
typedef struct { char s[CMD_MAX]; } cmd_t;
extern QueueHandle_t ble_cmd_q;
void ble_cmd_init(void);

/* ---- ble_v2x.c: the Car2X stream service; without Car2X these do nothing */
#ifdef CONFIG_LOGGER_V2X
extern const ble_uuid128_t ble_v2x_svc_uuid;
void ble_v2x_init(void);                        /* before the NimBLE start */
bool ble_v2x_add_services(void);
void ble_v2x_on_connect(void);
void ble_v2x_on_disconnect(void);
void ble_v2x_on_subscribe(const struct ble_gap_event *ev);
void ble_v2x_on_stop(void);
void ble_v2x_tx_active(bool on);                /* a text message is on its way: the radio stays */
#else
static inline void ble_v2x_init(void) {}
static inline bool ble_v2x_add_services(void) { return true; }
static inline void ble_v2x_on_connect(void) {}
static inline void ble_v2x_on_disconnect(void) {}
static inline void ble_v2x_on_subscribe(const struct ble_gap_event *ev) { (void)ev; }
static inline void ble_v2x_on_stop(void) {}
static inline void ble_v2x_tx_active(bool on) { (void)on; }
#endif
