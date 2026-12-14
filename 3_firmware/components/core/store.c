/* The flash buffer for a logger without microSD: packed lines in a ring of flash sectors. */
#include "core.h"
#include <string.h>

/* ================================================================ packed lines */
static const char *dict[PK_MAX];
static size_t ndict;
static uint32_t dict_hash;

/* The profile's value names, then the ones the logger adds to every round. Built once at start-up,
 * before the tasks that pack and unpack run (pk_dict_id). */
static void dict_build(void)
{
    if (ndict) return;
    static const char *const extra[] = { "soc_bms_pct", "soc_pct", "power_kw", "vbat_v" };
    const char *names[PK_MAX];
    size_t n = 0;
    const pf_profile_t *p = &profile_meb;
    size_t total = 0;
    for (size_t q = 0; q < p->nqueries; q++) total += p->queries[q].nvals;
    for (size_t i = 0; i < total + sizeof extra / sizeof extra[0] && n < PK_MAX; i++) {
        const char *nm;
        if (i < total) {
            size_t q = 0, k = i;
            while (k >= p->queries[q].nvals) k -= p->queries[q++].nvals;
            nm = p->queries[q].vals[k].name;
        } else nm = extra[i - total];
        bool dup = false;
        for (size_t j = 0; j < n && !dup; j++) dup = !strcmp(names[j], nm);
        if (!dup) names[n++] = nm;
    }
    uint32_t h = 2166136261u;
    for (size_t j = 0; j < n; j++)
        for (const char *c = names[j];; c++) { h = (h ^ (uint8_t)*c) * 16777619u; if (!*c) break; }
    memcpy(dict, names, n * sizeof names[0]);
    dict_hash = h;
    ndict = n;
}

uint32_t pk_dict_id(void) { dict_build(); return dict_hash; }

void pk_reset(pk_state_t *s) { for (size_t i = 0; i < PK_MAX; i++) s->prev[i][0] = 0; }

static int dict_find(const char *name, size_t len)
{
    for (size_t i = 0; i < ndict; i++)
        if (!strncmp(dict[i], name, len) && dict[i][len] == 0) return (int)i;
    return -1;
}

static void remember(pk_state_t *s, size_t i, const char *v, size_t vl)
{
    if (vl < PK_VAL) { memcpy(s->prev[i], v, vl); s->prev[i][vl] = 0; }
    else s->prev[i][0] = 0;
}

/* With cap >= strlen(line) + 1 it never runs out of room: a code is shorter than "name=". */
size_t pk_pack(pk_state_t *s, const char *line, uint8_t *out, size_t cap)
{
    dict_build();
    for (const char *c = line; *c; c++) if ((uint8_t)*c >= 0x80) return 0;     /* before the state changes */
    const char *f = line;
    int sp = 0;
    while (*f && sp < 2) if (*f++ == ' ') sp++;
    size_t o = (size_t)(f - line);
    if (sp < 2 || o > cap) return 0;
    memcpy(out, line, o);
    while (*f) {
        const char *end = f + strcspn(f, ",");
        const char *eq = memchr(f, '=', (size_t)(end - f));
        int i = eq && eq + 1 < end ? dict_find(f, (size_t)(eq - f)) : -1;
        if (i >= 0) {
            const char *v = eq + 1;
            size_t vl = (size_t)(end - v);
            bool same = vl < PK_VAL && !strncmp(s->prev[i], v, vl) && s->prev[i][vl] == 0;
            if (o + 1 + (same ? 0 : vl) > cap) return 0;
            out[o++] = (uint8_t)(0x80 + i);
            if (!same) { memcpy(out + o, v, vl); o += vl; }
            remember(s, (size_t)i, v, vl);
        } else {
            size_t l = (size_t)(end - f);
            if (o + 1 + l > cap) return 0;
            out[o++] = ',';
            memcpy(out + o, f, l); o += l;
        }
        f = *end ? end + 1 : end;
    }
    return o;
}

size_t pk_unpack(pk_state_t *s, const uint8_t *in, size_t n, char *out, size_t cap)
{
    dict_build();
    size_t i = 0, o = 0;
    int sp = 0;
    while (i < n && sp < 2) {
        if (in[i] >= 0x80 || o + 1 >= cap) return 0;
        if (in[i] == ' ') sp++;
        out[o++] = (char)in[i++];
    }
    if (sp < 2) return 0;
    bool first = true;
    while (i < n) {
        uint8_t b = in[i++];
        size_t j = i;
        while (j < n && in[j] < 0x80 && in[j] != ',') j++;
        const char *name = NULL, *v = (const char *)in + i;
        size_t vl = j - i;
        if (b >= 0x80) {
            size_t k = b - 0x80u;
            if (k >= ndict) return 0;
            if (!vl) { v = s->prev[k]; vl = strlen(v); if (!vl) return 0; }
            else remember(s, k, v, vl);
            name = dict[k];
        } else if (b != ',') return 0;
        size_t nl = name ? strlen(name) : 0;
        if (o + !first + (name ? nl + 1 : 0) + vl + 1 > cap) return 0;
        if (!first) out[o++] = ',';
        if (name) { memcpy(out + o, name, nl); o += nl; out[o++] = '='; }
        memcpy(out + o, v, vl); o += vl;
        first = false;
        i = j;
    }
    out[o] = 0;
    return o;
}

/* ================================================================ flash ring */
#define FLOG_MAGIC 0x474F4C42u               /* "BLOG" */
enum { REC_OPEN = 0xFF, REC_WAITING = 0xFE, REC_SENT = 0x00 };

typedef struct { uint32_t magic, seq; uint16_t epoch, spare; uint32_t dict; } flog_hdr_t;
_Static_assert(sizeof(flog_hdr_t) == FLOG_HDR, "sector header size");

static bool rec_head(const uint8_t r[3], uint32_t off, uint32_t *len)
{
    *len = r[1] | (uint32_t)r[2] << 8;
    return *len != 0xFFFF && *len > 0 && off + 3 + *len <= FLOG_SECT;   /* else: end of what was written */
}

void flog_scan(flog_t *f)
{
    if (f->nsect > FLOG_MAXS) f->nsect = FLOG_MAXS;
    f->cur = -1; f->off = 0;
    for (uint32_t s = 0; s < f->nsect; s++) {
        flog_hdr_t h;
        f->seq[s] = 0; f->unsent[s] = 0;
        if (!f->read(f->ctx, s * FLOG_SECT, &h, sizeof h) || h.magic != FLOG_MAGIC || h.spare != 0xFFFF || h.seq == 0 || h.seq >= 0xFFFFFF00u) continue;
        if (f->ext_first && s >= f->ext_first && h.seq < f->ext_min_seq) continue;
        f->seq[s] = h.seq; f->epoch[s] = h.epoch;
        uint32_t off = FLOG_HDR, len;
        uint8_t r[3];
        while (off + 3 <= FLOG_SECT && f->read(f->ctx, s * FLOG_SECT + off, r, 3) && rec_head(r, off, &len)) {
            if (r[0] == REC_WAITING) f->unsent[s]++;
            off += 3 + len;
        }
    }
}

size_t flog_room(const flog_t *f, uint16_t epoch)
{
    if (f->cur < 0 || f->epoch[f->cur] != epoch || f->off + 3 >= FLOG_SECT) return 0;
    return FLOG_SECT - f->off - 3;
}

bool flog_open(flog_t *f, uint16_t epoch, uint32_t dict, uint32_t *dropped)
{
    uint32_t max = 0;
    int newest = -1;
    for (uint32_t s = 0; s < f->nsect; s++) if (f->seq[s] > max) { max = f->seq[s]; newest = (int)s; }
    /* an empty sector first (the ring just grew into the free firmware slot), else the oldest */
    uint32_t s = newest < 0 ? 0 : ((uint32_t)newest + 1) % f->nsect;
    for (uint32_t k = 0, t = s; k < f->nsect; k++, t = (t + 1) % f->nsect) if (!f->seq[t]) { s = t; goto pick; }
    for (uint32_t t = 0; t < f->nsect; t++) if (f->seq[t] < f->seq[s]) s = t;
pick:
    *dropped = f->unsent[s];
    f->cur = -1; f->seq[s] = 0; f->unsent[s] = 0;
    flog_hdr_t h = { FLOG_MAGIC, max + 1, epoch, 0xFFFF, dict };
    if (!f->erase(f->ctx, s * FLOG_SECT) || !f->write(f->ctx, s * FLOG_SECT, &h, sizeof h)) return false;
    f->seq[s] = max + 1; f->epoch[s] = epoch; f->cur = (int)s; f->off = FLOG_HDR;
    return true;
}

bool flog_append(flog_t *f, const uint8_t *rec, size_t n)
{
    if (f->cur < 0 || n == 0 || f->off + 3 + n > FLOG_SECT) return false;
    uint32_t at = (uint32_t)f->cur * FLOG_SECT + f->off;
    uint8_t len[2] = { (uint8_t)n, (uint8_t)(n >> 8) }, st = REC_WAITING;
    /* length and line first, the state byte last: a power loss in between leaves a record that is skipped */
    if (!f->write(f->ctx, at + 1, len, 2) || !f->write(f->ctx, at + 3, rec, n) || !f->write(f->ctx, at, &st, 1)) {
        f->cur = -1;                                 /* never write behind a half record */
        return false;
    }
    f->off += 3 + (uint32_t)n;
    f->unsent[f->cur]++;
    return true;
}

int flog_next(const flog_t *f, uint32_t after_seq)
{
    int best = -1;
    for (uint32_t s = 0; s < f->nsect; s++)
        if (f->unsent[s] && f->seq[s] > after_seq && (best < 0 || f->seq[s] < f->seq[best])) best = (int)s;
    return best;
}

bool flog_mark(flog_t *f, int s, uint32_t seq, uint32_t off)
{
    if (s < 0 || (uint32_t)s >= f->nsect || f->seq[s] != seq || !f->unsent[s]) return false;   /* erased meanwhile */
    uint8_t st = REC_SENT;
    if (!f->write(f->ctx, (uint32_t)s * FLOG_SECT + off, &st, 1)) return false;
    f->unsent[s]--;
    return true;
}

uint32_t flog_waiting(const flog_t *f)
{
    uint32_t n = 0;
    for (uint32_t s = 0; s < f->nsect; s++) n += f->unsent[s];
    return n;
}

unsigned flog_fill_pct(const flog_t *f)
{
    uint32_t n = 0;
    for (uint32_t s = 0; s < f->nsect; s++) n += f->unsent[s] > 0;
    return f->nsect ? (unsigned)(n * 100 / f->nsect) : 0;
}

bool flog_walk(const uint8_t *buf, uint32_t *seq, uint16_t *epoch, uint32_t *dict, flog_rec_fn fn, void *ctx)
{
    flog_hdr_t h;
    memcpy(&h, buf, sizeof h);
    if (h.magic != FLOG_MAGIC) return false;
    *seq = h.seq; *epoch = h.epoch; *dict = h.dict;
    uint32_t off = FLOG_HDR, len;
    while (off + 3 <= FLOG_SECT && rec_head(buf + off, off, &len)) {
        if (buf[off] != REC_OPEN) fn(ctx, off, buf[off] == REC_WAITING, buf + off + 3, len);
        off += 3 + len;
    }
    return true;
}
