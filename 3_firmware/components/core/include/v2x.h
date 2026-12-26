/* Car2X (ETSI ITS-G5, 802.11p on 5.9 GHz): decoding the frames the radio catches, finding the own car
 * among the senders, and its lines for the card. Builds and is tested on a PC like core.h.
 * Frame layout: [802.11 MAC 24..32][LLC/SNAP 8, ethertype 0x8947][GN basic 4]
 *               ([IEEE 1609.2 envelope] around:) [GN common 8][GN extended][BTP-B 4][ITS PDU, UPER]
 * Ported from v2x2map-ios (ItsG5Decoder.swift, UperParsers.swift; MIT). */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define V2X_ETHERTYPE 0x8947
#define V2X_PORT_CAM 2001

typedef struct {
    uint8_t mac[6];          /* 802.11 sender; changes with the pseudonym every few minutes */
    bool secured;            /* inside a 1609.2 envelope (signed, not encrypted) */
    uint16_t port;           /* BTP-B destination port: what the payload is */
    uint32_t tst;            /* GN timestamp of the position: ms of ITS time (since 2004) mod 2^32 */
    bool has_pos;
    double lat, lon, speed_kmh, heading_deg;   /* heading NAN: unknown */
    /* CAM only (cam true); NAN or -1 where the sender left a field out */
    bool cam;
    int station_type;        /* 5 car, 6 bus, 15 roadside unit, ... */
    int drive_dir;           /* 0 forward, 1 backward, 2 unknown */
    double alt_m, acc_long, acc_lat, acc_vert;  /* m/s², acc_long < 0: braking */
    double yaw_dps;          /* °/s, + = left */
    double curvature;        /* 1/m, + = left */
    double steer_deg;        /* steering wheel */
    int accel_ctl;           /* bits: 64 brake pedal, 32 gas pedal, 16 emergency brake, 8 collision warning, 4 ACC, 2 cruise control, 1 limiter */
    int lights;              /* bits: 128 low beam, 64 high beam, 32 left, 16 right, 8 daytime, 4 reverse, 2 fog, 1 parking; low-frequency CAMs only */
} v2x_msg_t;

/* false: not an ITS-G5 frame, or too short to read */
bool v2x_decode(const uint8_t *frame, size_t n, v2x_msg_t *m);

/* The own car. It is the sender at the car's position (from OBD) with its speed; afterwards it is
 * followed through its pseudonym changes: the old address falls silent, a new one carries on where it
 * stopped. A new address counts only once the old one has been quiet, so a car alongside is not taken;
 * every frame of the old one starts that over. */
typedef struct {
    bool locked;
    uint8_t mac[6];
    double lat, lon, kmh;
    int64_t t_ms;                    /* last frame of the own car */
    bool cand;                       /* a new address that may be the own car after a pseudonym change */
    uint8_t cand_mac[6];
    double cand_d;                   /* its first distance from where the own car was last heard */
    int cand_n;
    uint32_t changes, locks;
} v2x_ego_t;
/* true if m comes from the own car. car_*: the newest OBD values, NAN if unknown. */
bool v2x_ego_feed(v2x_ego_t *e, const v2x_msg_t *m, int64_t now_ms, double car_lat, double car_lon, double car_kmh);

/* Parked, the car must not be asked anything, but its own messages tell when it is driven again: a sender that stays
 * as loud as only the own car is, over a longer way than another one passing by. Zero the struct on parking. */
typedef struct { uint8_t mac[6]; int n; double lat0, lon0, lat, lon; } v2x_way_t;      /* first and last position */
typedef struct { v2x_way_t way[4]; } v2x_park_t;                                       /* the one heard last comes first */
bool v2x_drove_off(v2x_park_t *p, const v2x_msg_t *m, int rssi);

/* stored line "V <dev_ms> lat=..,lon=..,..." of the own car's message (table cam); 0 if it does not fit */
size_t v2x_line(const v2x_msg_t *m, int64_t dev_ms, char *out, size_t cap);
