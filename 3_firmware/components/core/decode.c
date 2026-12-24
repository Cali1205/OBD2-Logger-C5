#include "core.h"
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ================================================================ decoding
 * The order is jolt's (frontend/obd-decode.js):
 *     raw = bytes, most significant first;  two's complement if sign;  raw &= mask
 *     val = (raw + pre_offset) / divider * factor + offset;  |val| if amount;  bounds */
/* One "48°46'33.6\"N" inside s (ISO-8859-1, degree sign 0xB0) -> signed degrees and its hemisphere letter. */
static bool dms_part(const uint8_t *s, size_t n, double *val, char *hemi)
{
    for (size_t i = 0; i < n; i++) {
        if (!isdigit(s[i])) continue;
        size_t j = i;
        double deg = 0, min = 0;
        while (j < n && isdigit(s[j])) deg = deg * 10 + (s[j++] - '0');
        if (j >= n || s[j] != 0xB0) { i = j - 1; continue; }
        size_t k = ++j;
        while (j < n && isdigit(s[j])) min = min * 10 + (s[j++] - '0');
        if (j == k || j >= n || s[j] != 0x27) {          /* apostrophe after the minutes */ i = j - 1; continue; }
        char sec[16]; size_t m = 0;
        for (++j; j < n && (isdigit(s[j]) || s[j] == '.') && m < sizeof sec - 1; j++) sec[m++] = (char)s[j];
        sec[m] = 0;
        if (!m || j + 1 >= n || s[j] != '"' || !s[j + 1] || !strchr("NSEW", s[j + 1])) { i = j - 1; continue; }
        char *end; double se = strtod(sec, &end);
        if (*end || min >= 60 || se >= 60) return false;          /* jolt: an unusable part is skipped */
        *hemi = (char)s[j + 1];
        *val = (deg + min / 60 + se / 3600) * (*hemi == 'S' || *hemi == 'W' ? -1 : 1);
        return true;
    }
    return false;
}

/* jolt's gpsDms: NUL-separated parts, assigned by hemisphere letter; both needed, 0/0 is no fix. */
static bool gps_dms(const uint8_t *b, size_t n, double *lat, double *lon)
{
    bool has_lat = false, has_lon = false;
    for (size_t p = 0; p < n;) {
        size_t e = p;
        while (e < n && b[e]) e++;
        double v; char h;
        if (dms_part(b + p, e - p, &v, &h)) {
            if ((h == 'N' || h == 'S') && fabs(v) <= 90) { *lat = v; has_lat = true; }
            else if ((h == 'E' || h == 'W') && fabs(v) <= 180) { *lon = v; has_lon = true; }
        }
        p = e + 1;
    }
    return has_lat && has_lon && !(*lat == 0 && *lon == 0);
}

bool pf_decode(const pf_val_t *v, const uint8_t *b, size_t n, double *out)
{
    if (v->decode != PF_LINEAR) {
        double lat = 0, lon = 0;
        if (!b || !gps_dms(b, n, &lat, &lon)) return false;
        if (v->decode != PF_GPS_ALT) { *out = v->decode == PF_GPS_LAT ? lat : lon; return true; }
        /* bytes 28-29 after the two strings: height above the WGS84 ellipsoid + 501 m (evDash's ID.3
         * decoder), 0 = none; minus the geoid gives sea level like a GPS chip's (checked against an iPhone) */
        if (n < 30 || (b[28] | b[29]) == 0) return false;
        *out = (b[28] << 8 | b[29]) - 501 - geoid_height_m(lat, lon);
        return true;
    }
    if (!b || v->len == 0 || v->len > 7 || n < (size_t)v->first + v->len) return false;
    int64_t raw = 0;
    bool all_ff = true;
    for (uint8_t i = 0; i < v->len; i++) { raw = raw * 256 + b[v->first + i]; all_ff = all_ff && b[v->first + i] == 0xFF; }
    if (all_ff && !v->sign && !v->has_mask) return false;   /* the ECU's "no value": odometer 16777215, speed 255 */
    if (v->sign) {
        int64_t lim = (int64_t)1 << (v->len * 8 - 1);
        if (raw >= lim) raw -= lim * 2;
    }
    if (v->has_mask) raw = (int64_t)((int32_t)raw & (int32_t)v->mask);   /* JS: 32-bit AND */
    double val = ((double)raw + v->pre_offset) / v->divider * v->factor + v->offset;
    if (v->amount) val = fabs(val);
    if (v->has_min && val < v->min) return false;
    if (v->has_max && val > v->max) return false;
    if (isnan(val)) return false;
    *out = val;
    return true;
}
