/* jolt's live report (jolt: backend/app/live/sources/jolt.py). */
#include "core.h"
#include <stdio.h>

size_t jolt_body(char *out, size_t cap, const char *token, const report_t *r)
{
    int n = snprintf(out, cap, "{\"token\":\"%s\",\"format\":\"jolt\",\"lat\":%.6f,\"lon\":%.6f,\"soc\":%.1f",
                     token, r->lat, r->lon, r->soc);
    if (r->has_speed && r->speed >= 0 && r->speed <= 500 && n > 0 && (size_t)n < cap)
        n += snprintf(out + n, cap - n, ",\"speed_kmh\":%.1f", r->speed);
    if (r->has_temp && r->temp >= -80 && r->temp <= 70 && n > 0 && (size_t)n < cap)
        n += snprintf(out + n, cap - n, ",\"outside_temp_c\":%.1f", r->temp);
    if (n > 0 && (size_t)n < cap) n += snprintf(out + n, cap - n, ",\"charges\":%s}", r->charging ? "true" : "false");
    return n <= 0 || (size_t)n >= cap ? 0 : (size_t)n;
}
