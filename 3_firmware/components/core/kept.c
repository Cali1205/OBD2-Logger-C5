/* Trip and charge summaries kept for the app: "<epoch> T|C <start_ms> <fields>". */
#include "core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

size_t kept_format(char *out, size_t cap, uint32_t epoch, const char *stored)
{
    int w = snprintf(out, cap, "%03X %s", (unsigned)(epoch & 0xFFF), stored);
    return w < 0 || (size_t)w >= cap ? 0 : (size_t)w;
}

bool kept_parse(const char *v, size_t len, uint32_t boot_epoch, int64_t now_ms,
                const char **word, const char **body, int64_t *ago_s)
{
    if (len < 7 || v[3] != ' ' || v[5] != ' ') return false;
    *word = v[4] == 'T' ? "trip" : v[4] == 'C' ? "charge" : NULL;
    if (!*word) return false;
    *body = v + 6;
    int64_t start = strtoll(v + 6, NULL, 10);
    *ago_s = (unsigned)strtoul(v, NULL, 16) == boot_epoch && start <= now_ms ? (now_ms - start) / 1000 : -1;
    return true;
}

void kept_add_utc(char *line, size_t cap, int64_t off_ms)
{
    size_t n = strlen(line);
    if (!off_ms || n < 3) return;
    char add[40];
    int w = snprintf(add, sizeof add, ",start_utc_s=%lldi", (long long)((strtoll(line + 2, NULL, 10) + off_ms) / 1000));
    if (w > 0 && n + (size_t)w < cap) memcpy(line + n, add, (size_t)w + 1);
}

void kept_strip_utc(char *line)
{
    char *p = strstr(line, ",start_utc_s=");
    if (p) *p = 0;
}
