/* Hardware-independent half of the logger. Everything in here builds and is tested on a PC. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "profile.h"

/* ---------------------------------------------------------------- ISO-TP (ISO 15765-2), receive side */
#define ISOTP_MAX 512
typedef struct {
    uint8_t buf[ISOTP_MAX];
    uint16_t len, expected;
    uint8_t next_sn;
    bool active;
} isotp_rx_t;

enum { ISOTP_MORE = 0, ISOTP_DONE = 1, ISOTP_SEND_FC = 2, ISOTP_ERR = -1 };
void isotp_rx_reset(isotp_rx_t *rx);
int isotp_rx_feed(isotp_rx_t *rx, const uint8_t *data, uint8_t n);
/* single frame with a request of n <= 7 bytes; always 8 bytes long */
void isotp_build_single(uint8_t out[8], const uint8_t *payload, uint8_t n, uint8_t pad);
/* flow control: continue, no block limit, no separation time */
void isotp_build_fc(uint8_t out[8], uint8_t pad);

/* ---------------------------------------------------------------- UDS */
enum { UDS_OK = 0, UDS_PENDING = 1, UDS_NEGATIVE = -1, UDS_MISMATCH = -2 };
/* Checks a complete response against the request; on UDS_OK *payload points behind the acknowledgement. */
int uds_check(const uint8_t *resp, size_t n, const uint8_t req[3], const uint8_t **payload, size_t *plen);

/* ---------------------------------------------------------------- decoding */
/* false = no usable value (too short, or outside the plausibility bounds) */
bool pf_decode(const pf_val_t *v, const uint8_t *b, size_t n, double *out);

/* ---------------------------------------------------------------- time */
typedef struct { int64_t dev_ms, utc_ms; } sync_pt_t;
/* Device clock -> UTC from the sync points of one epoch (sorted by dev_ms); linear between two points,
 * constant offset outside. false if there is no point. */
bool timefix_map(const sync_pt_t *pts, size_t n, int64_t dev_ms, int64_t *utc_ms);
/* Lines waiting in RAM (no card): newline-terminated, oldest first. gone counts the bytes ever taken
 * from the front, so an upload can tell what it sent even if a full buffer dropped lines meanwhile. */
typedef struct { char *buf; size_t cap, len; uint64_t gone; } ring_t;
bool ring_put(ring_t *r, const char *line);       /* drops the oldest lines for room; false if line > cap */
void ring_drop(ring_t *r, uint64_t upto);         /* forgets everything before stream offset upto */
/* "Wed, 11 Nov 2026 13:14:15 GMT" -> seconds since 1970; -1 if unreadable */
int64_t http_date_parse(const char *s);

/* ---------------------------------------------------------------- text helpers */
/* appends "name=value" (comma first if the buffer is not empty); value with up to 3 decimals, no trailing zeros */
size_t lp_field(char *buf, size_t cap, size_t len, const char *name, double v);
size_t lp_field_prec(char *buf, size_t cap, size_t len, const char *name, double v, int decimals);
size_t lp_field_int(char *buf, size_t cap, size_t len, const char *name, int64_t v);
/* tag value: escapes comma, space, equals */
void lp_escape_tag(char *out, size_t cap, const char *in);

/* ---------------------------------------------------------------- configuration (key=value lines) */
#define CFG_WIFI_MAX 4
typedef struct {
    char wifi_ssid[CFG_WIFI_MAX][33], wifi_pass[CFG_WIFI_MAX][65];
    char influx_url[128], influx_db[48], influx_token[160], vehicle[32];
    int interval_s;        /* seconds between two read rounds */
    double v_awake;        /* above this voltage at pin 16 the DC/DC runs: car on or charging */
    int quiet_after_s;     /* no driving, no charging for this long: stop asking */
    int quiet_len_s;       /* how long the bus is left alone before the voltage decides */
    int sleep_check_s;     /* deep sleep between two voltage checks */
    int upload_every_s;    /* how often to look for a known network */
    int pending_retry_s;   /* parked with data left: how often to try */
    int trip_gap_s;        /* standstill that ends a trip */
    int keep_files;        /* 1 = keep uploaded files on the card (renamed) */
    int can_pad;           /* padding byte of request frames */
    int ble;               /* 1 = Bluetooth LE for the app */
    int ble_pin;           /* six-digit passkey a phone asks for when it pairs */
    char ble_name[30];     /* advertised name */
    char jolt_url[128];    /* jolt server for live reports, empty = none */
    char jolt_token[72];   /* the vehicle's logger token from jolt */
    int jolt_every_s;      /* seconds between two live reports */
} cfg_t;

/* Every key of CONFIG.TXT. One table drives parsing, validation, writing the file back and the
 * configuration dialogue over Bluetooth. */
typedef enum { CF_STR, CF_INT, CF_REAL } cf_type_t;
typedef struct {
    const char *key;
    cf_type_t type;
    uint16_t off, size;    /* place in cfg_t; for strings size includes the terminating zero */
    double min, max;       /* numbers: allowed range; strings: min 1 = must not be empty */
    bool secret;           /* never sent back, only whether it is set */
} cfg_field_t;
extern const cfg_field_t cfg_fields[];
extern const size_t cfg_nfields;
const cfg_field_t *cfg_find(const char *key);

enum { CFG_OK = 0, CFG_UNKNOWN = -1, CFG_BAD_VALUE = -2 };
void cfg_defaults(cfg_t *c);
/* One value. A number must parse completely and lie in its range, a string must fit. On failure c is unchanged. */
int cfg_set(cfg_t *c, const char *key, const char *val);
/* One CONFIG.TXT line; comments and blank lines are fine. false for an unknown key or a bad value,
 * which then keeps its previous setting. */
bool cfg_line(cfg_t *c, const char *line);
/* The value as text. With redact a secret reads "***" when set and "" when empty. 0 if out is too small. */
size_t cfg_get(const cfg_t *c, const cfg_field_t *f, char *out, size_t cap, bool redact);
/* CONFIG.TXT anew from its old text: comments, order and foreign lines stay, every known key gets its
 * current value, missing keys that differ from the default are appended. 0 if out is too small. */
size_t cfg_rewrite(const cfg_t *c, const char *old_text, char *out, size_t cap);

/* ---------------------------------------------------------------- trips and charges */
typedef struct {
    int64_t dev_ms;
    bool has_soc, has_odo, has_speed, has_current, has_voltage, has_dis, has_chg, has_temp, has_gps;
    double soc, odo, speed, current_a, voltage_v, dis_kwh, chg_kwh, outside_c, lat, lon;
} sample_t;

typedef struct {
    bool active;
    int64_t start_ms, last_ms, last_active_ms;
    double soc0, soc1, odo0, odo1, dis0, dis1, chg0, chg1;
    bool has_soc, has_odo, has_dis, has_chg, has_gps;
    double lat0, lon0, lat1, lon1;           /* first and last car GPS fix */
    double vmax, pmax_kw, psum_kw, tsum; int pn, tn;
} sess_acc_t;

typedef struct {
    sess_acc_t trip, charge;
    int charge_streak;
    int trip_gap_ms;
} sess_t;

void sess_init(sess_t *s, int trip_gap_s);
/* Feeds one sample. If a trip or a charge ended, writes a line "T <dev_ms> <fields>" or
 * "C <dev_ms> <fields>" (without newline) into out and returns its length; 0 otherwise.
 * Call again with the same sample until it returns 0 (a trip can end where a charge begins). */
size_t sess_feed(sess_t *s, const sample_t *x, char *out, size_t cap);
/* The car goes to sleep: close whatever is open. Call until it returns 0. */
size_t sess_flush(sess_t *s, char *out, size_t cap);
/* The running trip or charge as sess_flush would close it now, without closing it; 0 if none. */
size_t sess_peek(const sess_t *s, char *out, size_t cap);
bool sess_busy(const sess_t *s, int64_t now_ms);   /* driving or charging right now */

/* Stored line "S|T|C <dev_ms> <fields>" -> line protocol "<table>,vehicle=<v> <fields> <utc_ms>".
 * Returns the length, 0 if the line is unusable. */
size_t line_to_lp(const char *line, const char *vehicle_tag, const sync_pt_t *pts, size_t npts,
                  char *out, size_t cap);
