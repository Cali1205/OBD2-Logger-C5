/* Hardware-independent half of the logger. Everything in here builds and is tested on a PC. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "profile.h"

/* ---------------------------------------------------------------- isotp.c: ISO-TP (ISO 15765-2), receive side */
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

/* ---------------------------------------------------------------- isotp.c: UDS */
enum { UDS_OK = 0, UDS_PENDING = 1, UDS_NEGATIVE = -1, UDS_MISMATCH = -2 };
/* Checks a complete response against the request; on UDS_OK *payload points behind the acknowledgement. */
int uds_check(const uint8_t *resp, size_t n, const uint8_t req[3], const uint8_t **payload, size_t *plen);
/* Record i of a 59 02 answer's payload (3 bytes code, 1 byte status); false past the last complete one. */
bool uds_dtc(const uint8_t *payload, size_t n, size_t i, uint32_t *code, uint8_t *status);

/* ---------------------------------------------------------------- decode.c (geoid.c) */
/* false = no usable value (too short, or outside the plausibility bounds) */
bool pf_decode(const pf_val_t *v, const uint8_t *b, size_t n, double *out);
/* EGM96 height of sea level above the WGS84 ellipsoid (geoid.c, generated) */
double geoid_height_m(double lat, double lon);

/* ---------------------------------------------------------------- text.c: clock references, RAM ring, dates, line protocol */
typedef struct { int64_t dev_ms, utc_ms; } sync_pt_t;
/* Device clock -> UTC from the sync points of one epoch (sorted by dev_ms); linear between two points,
 * constant offset outside. false if there is no point. */
bool timefix_map(const sync_pt_t *pts, size_t n, int64_t dev_ms, int64_t *utc_ms);
/* Lines waiting in RAM (no card): newline-terminated, oldest first. gone counts the bytes ever taken
 * from the front, so an upload can tell what it sent even if a full buffer dropped lines meanwhile. */
typedef struct { char *buf; size_t cap, len; uint64_t gone; uint32_t dropped; } ring_t;
bool ring_put(ring_t *r, const char *line);       /* drops the oldest lines for room; false if line > cap */
void ring_drop(ring_t *r, uint64_t upto);         /* forgets everything before stream offset upto */
/* "Wed, 11 Nov 2026 13:14:15 GMT" -> seconds since 1970; -1 if unreadable */
int64_t http_date_parse(const char *s);
/* OCU answer to 22 22 B3 (behind 62 22 B3): ?? YY MM DD hh mm ss, binary, UTC (sniffed 2026-12-09)
 * -> ms since 1970 in the middle of that second; -1 if implausible */
int64_t meb_car_utc_ms(const uint8_t *pl, size_t pn);

/* appends "name=value" (comma first if the buffer is not empty); value with up to 3 decimals, no trailing zeros */
size_t lp_field(char *buf, size_t cap, size_t len, const char *name, double v);
size_t lp_field_prec(char *buf, size_t cap, size_t len, const char *name, double v, int decimals);
size_t lp_field_int(char *buf, size_t cap, size_t len, const char *name, int64_t v);
/* tag value: escapes comma, space, equals */
void lp_escape_tag(char *out, size_t cap, const char *in);
void url_encode(char *out, size_t cap, const char *in);      /* for a query value */
/* InfluxDB's answer arrives in pieces: seen (0 at first) goes through influx_scan for each of them, then
 * influx_written says whether the batch is done with. */
size_t influx_scan(size_t seen, const char *data, size_t n);
bool influx_written(int status, size_t seen, const char *start);     /* start: the first bytes of the answer */

/* ---------------------------------------------------------------- text.c: a request handed to the phone (PROTOCOL.md) */
/* the body's next line from *pos (0 at first), without its '\n'; false: no more */
bool up_next(const char *body, size_t len, size_t *pos, const char **line, size_t *n);
size_t up_bytes(const char *body, size_t len);       /* what "up-end" says: every line with its '\n' */
/* "<id> <status> <answer>" from the app; false: unreadable or not the answer to request id. text is cut to cap. */
bool up_reply(const char *arg, uint32_t id, int *status, char *text, size_t cap);

/* ---------------------------------------------------------------- cfg.c: configuration (key=value lines) */
#define CFG_WIFI_MAX 4
typedef struct {
    char wifi_ssid[CFG_WIFI_MAX][33], wifi_pass[CFG_WIFI_MAX][65];
    char influx_url[128], influx_db[48], influx_token[160], vehicle[32];
    int interval_s;        /* seconds between two read rounds */
    double v_awake;        /* above this voltage at pin 16 the DC/DC runs: car on or charging */
    int quiet_after_s;     /* standing in P, or no answer, for this long: stop asking */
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
    int car2x;             /* 1 = receive Car2X (5.9 GHz 802.11p) while driving; WLAN only when standing */
    int upload_fill_pct;   /* Car2X: WLAN windows on the road only once the flash buffer is this full (0: at every stop) */
    int upload_force_pct;  /* Car2X: from this fill on WLAN windows also while moving (0: never) */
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

/* ---------------------------------------------------------------- session.c: trips and charges */
typedef struct {
    int64_t dev_ms;
    bool has_soc, has_odo, has_speed, has_current, has_voltage, has_dis, has_chg, has_temp, has_gps,
         has_alt, has_mode, has_gear, has_aux, has_torque, has_rpm;
    double soc, odo, speed, current_a, voltage_v, dis_kwh, chg_kwh, outside_c, lat, lon,
           alt, mode, gear, aux_kw, torque_nm, rpm;
} sample_t;

/* May the car be asked? A locked car takes a request for a break-in and sounds the alarm, and it cannot be asked
 * whether it is locked. So the asking ends when the car is switched off - that comes before the locking - and
 * nothing the car would have to be asked for starts it again. */
/* ASK: it is on. WAIT: not known, go on for now. AGAIN: looks switched off, ask once more in a second */
typedef enum { USE_ASK, USE_WAIT, USE_AGAIN, USE_STOP } use_act_t;
typedef struct {
    int wait_ms, quiet_ms;                   /* asks this long: a car that is not on yet; one standing in P */
    int64_t since;
    bool seen, moving, in_gear;              /* seen: it was on */
    uint8_t off;                             /* rounds in a row that say it is off */
} use_t;
void use_init(use_t *u, int64_t now_ms, int wait_s, int quiet_s);
use_act_t use_feed(use_t *u, const sample_t *x);

typedef struct {
    bool active;
    int64_t start_ms, last_ms, last_active_ms;
    double soc0, soc1, odo0, odo1, dis0, dis1, chg0, chg1;
    bool has_soc, has_odo, has_dis, has_chg, has_gps;
    double lat0, lon0, lat1, lon1;           /* first and last car GPS fix */
    double vmax, pmax_kw, psum_kw, tsum; int pn, tn;
    bool has_alt; double alt, up_m, down_m;               /* alt: height the metres are counted from */
    double rpm_sum, rpm_kmh, brake_kw, brake_nmkmh; int brake_n;   /* recuperation, see acc_add */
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

/* Stored line "S|T|C <dev_ms> <fields>" -> line protocol "<table>,vehicle=<v> <fields> <utc_ms>".
 * Returns the length, 0 if the line is unusable. */
size_t line_to_lp(const char *line, const char *vehicle_tag, const sync_pt_t *pts, size_t npts,
                  char *out, size_t cap);

/* ---------------------------------------------------------------- syncs.c: sync points */
/* Appends a point to a list kept strictly ascending in dev_ms and returns the new count. A point that goes
 * backwards with another offset to real time means the epoch number was used before: the list starts over. */
size_t sync_pt_add(sync_pt_t *pts, size_t n, size_t max, int64_t dev_ms, int64_t utc_ms);
/* the same for a SYNC.CSV line "EEE,dev_ms,utc_ms", if it belongs to this epoch */
size_t sync_pt_line(sync_pt_t *pts, size_t n, size_t max, uint32_t epoch, const char *line);
/* The list without a card, stored in NVS as it is (don't change the layout). */
typedef struct { uint16_t epoch; int64_t dev, utc; } nsync_t;
typedef bool (*sync_waiting_fn)(void *ctx, uint16_t epoch);      /* lines of this epoch still wait for upload */
/* false: nothing new. When full, the epoch being added keeps its points. */
bool sync_list_add(nsync_t *list, size_t *n, size_t max, uint16_t epoch, int64_t dev, int64_t utc,
                   sync_waiting_fn waiting, void *ctx);
size_t sync_list_points(const nsync_t *list, size_t n, uint16_t epoch, sync_pt_t *pts, size_t max);

/* ---------------------------------------------------------------- round.c: one read round */
enum { Q_OK = 0, Q_NO_ANSWER = -1, Q_NEGATIVE = -2, Q_TX_FAILED = -3 };
/* One request of n bytes (service, one to three identifiers), one complete answer. On Q_OK *pl points behind the
 * echo of the first identifier. */
typedef int (*ask_fn)(const pf_addr_t *a, const uint8_t *req, uint8_t n, const uint8_t **pl, size_t *pn);
typedef struct {                                 /* zeroed before round 0 */
    struct { uint8_t len, fail : 2, dropped : 1; } q[PF_QUERIES];        /* len: payload bytes when last asked alone, 0: no answer */
    uint32_t alone_until[PF_ADDRS];              /* a unit that did not take several identifiers is asked one by one up to this round */
} round_t;
/* Asks all queries that are due and decodes the answers into line ("name=value,..."); miss gets the reasons for
 * missing values. x->has_soc stays false without a charge level. Both texts are empty if the required query failed
 * (the car sleeps). Returns how many queries were answered. */
int round_read(round_t *r, uint32_t round, ask_fn ask, char *line, size_t cap, char *miss, size_t mcap, sample_t *x);
void round_value(sample_t *x, double *soc_raw, const char *name, double v);    /* one decoded value */
/* soc_bms_pct, soc_pct and power_kw appended to the line; only with a soc_raw */
size_t round_derived(char *line, size_t cap, size_t len, sample_t *x, double soc_raw);

/* ---------------------------------------------------------------- status_json.c: the app's status */
typedef struct {
    const char *state, *ssid, *fw, *vehicle, *wifi_err, *store, *upload_err, *reset;   /* ssid, vehicle, wifi_err, upload_err are escaped */
    double vbat;
    bool pending, pairing, card;
    int64_t upload_s, jolt_s, trip_s, charge_s, uptime_s;          /* the first four: -1 = none */
    uint32_t rounds, heap, lost;
    int buf_pct;                                                   /* -1: a card, or RAM only */
} logger_status_t;
size_t json_str(char *out, size_t cap, const char *in);            /* JSON string body, cut to fit */
size_t status_json(char *out, size_t cap, const logger_status_t *s);       /* 0: does not fit */

/* ---------------------------------------------------------------- kept.c: summaries kept for the app */
size_t kept_format(char *out, size_t cap, uint32_t epoch, const char *stored);  /* "<epoch> T|C <start_ms> <fields>" */
/* A kept text of len bytes (with the zero) back into "trip"/"charge", "<start_ms> <fields>" and the seconds
 * since it began, -1 if that was in another power-on. false: not one. */
bool kept_parse(const char *v, size_t len, uint32_t boot_epoch, int64_t now_ms,
                const char **word, const char **body, int64_t *ago_s);
/* ",start_utc_s=<s>i" for the app at the end of a stored line "T|C <start_ms> <fields>"; off_ms = UTC - device
 * clock, 0: unknown. Left as it is if it does not fit. strip takes it off again. */
void kept_add_utc(char *line, size_t cap, int64_t off_ms);
void kept_strip_utc(char *line);

/* ---------------------------------------------------------------- jolt.c: live report */
typedef struct { bool fresh, has_speed, has_temp, charging; int64_t dev_ms; double lat, lon, soc, speed, temp; } report_t;
size_t jolt_body(char *out, size_t cap, const char *token, const report_t *r);   /* 0: does not fit */

/* ---------------------------------------------------------------- store.c: packed lines */
/* A stored line "S <dev_ms> name=value,..." made smaller for the flash buffer: the header stays text,
 * a known field name becomes one byte (0x80 + its index), and a value equal to the one before in the
 * same sector is left out. Unknown fields stay text behind a ','. State starts empty in every sector. */
#define PK_MAX 127                   /* codes 0x80..0xFE */
#define PK_VAL 16                    /* longer values are always written out */
typedef struct { char prev[PK_MAX][PK_VAL]; } pk_state_t;
void pk_reset(pk_state_t *s);
uint32_t pk_dict_id(void);           /* changes when the field list does: older sectors cannot be read */
size_t pk_pack(pk_state_t *s, const char *line, uint8_t *out, size_t cap);              /* 0: cannot */
size_t pk_unpack(pk_state_t *s, const uint8_t *in, size_t n, char *out, size_t cap);    /* 0: corrupt */

/* ---------------------------------------------------------------- store.c: flash buffer */
/* A ring of 4 kB sectors on NOR flash (writes only clear bits). Sector: 16-byte header (magic, sequence,
 * epoch, dictionary), then records [state][length lo][length hi][packed line]. state 0xFF: written but
 * not committed (power lost), 0xFE: waiting for upload, 0x00: uploaded. Each power-on starts a new
 * sector; when all are used the oldest is erased, waiting or not. */
#define FLOG_SECT 4096
#define FLOG_HDR 16
#define FLOG_MAXS 560
typedef struct {
    bool (*read)(void *ctx, uint32_t off, void *buf, size_t n);
    bool (*write)(void *ctx, uint32_t off, const void *buf, size_t n);
    bool (*erase)(void *ctx, uint32_t off);              /* one sector */
    void *ctx;
    uint32_t nsect;
    uint32_t seq[FLOG_MAXS];         /* 0: empty */
    uint16_t epoch[FLOG_MAXS];
    uint16_t unsent[FLOG_MAXS];
    int cur;                         /* sector being written, -1: none yet */
    uint32_t off;                    /* write position in it */
    uint32_t ext_first;              /* first sector in the free firmware slot, 0: none */
    uint32_t ext_min_seq;            /* sectors from ext_first on that are older are left-overs: empty */
} flog_t;
void flog_scan(flog_t *f);           /* after a start: what the sectors hold */
size_t flog_room(const flog_t *f, uint16_t epoch);   /* largest record the open sector takes for this epoch */
/* opens the next sector for this epoch; *dropped = records erased before they went out */
bool flog_open(flog_t *f, uint16_t epoch, uint32_t dict, uint32_t *dropped);
bool flog_append(flog_t *f, const uint8_t *rec, size_t n);         /* false: sector closed, open the next */
int flog_next(const flog_t *f, uint32_t after_seq);  /* oldest sector after after_seq with waiting records */
bool flog_mark(flog_t *f, int s, uint32_t seq, uint32_t off);      /* record at off uploaded */
uint32_t flog_waiting(const flog_t *f);
unsigned flog_fill_pct(const flog_t *f);   /* share of sectors that still hold waiting records */
/* walks a sector read into buf: calls back for every committed record, in order */
typedef void (*flog_rec_fn)(void *ctx, uint32_t off, bool waiting, const uint8_t *rec, size_t n);
bool flog_walk(const uint8_t *buf, uint32_t *seq, uint16_t *epoch, uint32_t *dict, flog_rec_fn fn, void *ctx);
