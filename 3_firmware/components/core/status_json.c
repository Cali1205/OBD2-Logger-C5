/* The status line for the app, as JSON. */
#include "core.h"
#include <stdio.h>

size_t json_str(char *out, size_t cap, const char *in)
{
    size_t o = 0;
    if (!cap) return 0;
    for (; *in && o + 7 < cap; in++) {
        unsigned char c = (unsigned char)*in;
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = (char)c; }
        else if (c < 0x20) o += (size_t)snprintf(out + o, cap - o, "\\u%04x", c);
        else out[o++] = (char)c;
    }
    out[o] = 0;
    return o;
}

size_t status_json(char *out, size_t cap, const logger_status_t *s)
{
    size_t o = 0;
#define PUT(...) do { int w_ = snprintf(out + o, cap - o, __VA_ARGS__); if (w_ < 0 || (size_t)w_ >= cap - o) return 0; o += (size_t)w_; } while (0)
#define STR(in, max) (o += json_str(out + o, cap - o < (max) ? cap - o : (max), in))
    PUT("{\"state\":\"%s\",\"vbat\":%.2f,\"pending\":%s,\"wifi\":\"", s->state, s->vbat, s->pending ? "true" : "false");
    STR(s->ssid, 80);
    PUT("\",\"upload_s\":%lld,\"jolt_s\":%lld,\"uptime_s\":%lld,\"rounds\":%lu,\"fw\":\"%s\",\"heap\":%lu,\"pairing\":%s,\"vehicle\":\"",
        (long long)s->upload_s, (long long)s->jolt_s, (long long)s->uptime_s, (unsigned long)s->rounds, s->fw,
        (unsigned long)s->heap, s->pairing ? "true" : "false");
    STR(s->vehicle, 200);
    PUT("\",\"card\":%s,\"trip_s\":%lld,\"charge_s\":%lld,\"wifi_err\":\"", s->card ? "true" : "false",
        (long long)s->trip_s, (long long)s->charge_s);
    STR(s->wifi_err, 180);
    PUT("\",\"store\":\"%s\",\"buf_pct\":%d,\"lost\":%lu,\"upload_err\":\"", s->store, s->buf_pct, (unsigned long)s->lost);
    STR(s->upload_err, 120);
    PUT("\",\"reset\":\"%s\"}", s->reset);
#undef STR
#undef PUT
    return o;
}
