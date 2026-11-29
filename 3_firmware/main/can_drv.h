/* The CAN controller as can_bus.c sees it. Exactly one implementation is compiled in (menuconfig -> OBD2 logger). */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

typedef struct { int64_t us; uint32_t id; bool ext; uint8_t len; uint8_t d[8]; } can_frame_t;   /* us: esp_timer time of reception */

/* every received frame is put into rxq as a can_frame_t */
bool candrv_start(QueueHandle_t rxq);
extern bool candrv_listen_only;            /* read by candrv_start: never ACK, never send (sniffer) */
void candrv_stop(void);
bool candrv_present(void);                 /* false: no transceiver, or one without supply */
bool candrv_send(uint32_t id, bool ext, const uint8_t data[8]);   /* true once the frame was acknowledged on the bus */

/* live state for the test page */
typedef struct { bool up; uint32_t rx_total, bus_err; uint16_t tec, rec; int state; } can_diag_t;
void candrv_diag(can_diag_t *d);
