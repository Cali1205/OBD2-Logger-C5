/* What v2x_radio.c, v2x_window.c and v2x_capture.c share. */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "sdkconfig.h"

#define MAX_FRAME 1600

typedef struct { int64_t dev_ms; int8_t rssi; uint16_t len; uint8_t b[]; } rx_t;

/* ---- v2x_radio.c */
bool v2x_radio_wanted(void);                   /* Car2X is running (a WLAN window stops it) */
uint32_t v2x_radio_stops(void);                /* counts v2x_radio_stop(), to see that someone else stopped it */

/* ---- v2x_window.c */
void v2x_window_cancel(void);
size_t v2x_window_fields(char *line, size_t cap, size_t n);    /* the last window, for the round's line */

/* ---- v2x_capture.c */
#ifdef CONFIG_LOGGER_V2X_CAPTURE
void cap_open(void);
void cap_put(const rx_t *r);
uint32_t v2x_cap_kb(void);
#else
static inline void cap_open(void) {}
static inline void cap_put(const rx_t *r) { (void)r; }
#endif
