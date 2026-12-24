/* Without a card:
 * The lines go packed into the flash partition "buf" (flog_t, store.c) and survive sleep and power loss.
 * The ring goes on into the firmware slot that is not running; an update takes it back once it is empty.
 * A logger whose partition table predates "buf" (updated over the air only) keeps them in RAM instead:
 * about 18 kB, a few minutes of driving, lost with a sleep or power loss.
 * The card is there for a whole power-on or not at all, so the file upload's buffers hold all of this
 * when it is not: no memory to spare on this chip (no PSRAM, WLAN and Bluetooth running). */
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "nvs.h"
#include "storage_priv.h"

static const char *TAG = "sd";

/* the flash buffer may take 4 kB on top: its ring over "buf" and the free slot needs 8 bytes a sector */
union storage_mem storage_mem;
_Static_assert(sizeof storage_mem.x <= sizeof storage_mem.f + 4096 && sizeof storage_mem.r <= sizeof storage_mem.f, "RAM of the card-less modes");
#define flog storage_mem.x.flog
#define syncs storage_mem.x.clk.syncs
#define nsyncs storage_mem.x.clk.nsyncs
static ring_t ram = { storage_mem.r.lines, sizeof storage_mem.r.lines, 0, 0, 0 };
static const esp_partition_t *buf_part, *ext_part;
static uint32_t dict_id, n_too_long;

static void sync_load(void)
{
    nvs_handle_t h;
    size_t len = sizeof syncs;
    nsyncs = 0;
    if (nvs_open("logger", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_blob(h, "sync", syncs, &len) == ESP_OK) nsyncs = len / sizeof syncs[0];
    nvs_close(h);
}

static bool epoch_waiting(void *ctx, uint16_t epoch)
{
    /* in RAM only the lines of this power-on wait, and that one is never given up (flog is not there then) */
    for (uint32_t s = 0; buf_part && s < flog.nsect; s++) if (flog.unsent[s] && flog.epoch[s] == epoch) return true;
    return false;
}

void flashbuf_add_sync(uint16_t epoch, int64_t dev, int64_t utc)
{
    if (!sync_list_add(syncs, &nsyncs, NSYNC, epoch, dev, utc, epoch_waiting, NULL)) return;
    nvs_handle_t h;
    if (nvs_open("logger", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "sync", syncs, nsyncs * sizeof syncs[0]);
    nvs_commit(h);
    nvs_close(h);
}

/* ring offsets: first the sectors of "buf", then the slot's behind its marker sector */
static const esp_partition_t *ring_part(uint32_t *off)
{
    if (*off < buf_part->size) return buf_part;
    *off -= buf_part->size - FLOG_SECT;
    return ext_part;
}
static bool part_read(void *c, uint32_t off, void *b, size_t n) { const esp_partition_t *p = ring_part(&off); return esp_partition_read(p, off, b, n) == ESP_OK; }
static bool part_write(void *c, uint32_t off, const void *b, size_t n) { const esp_partition_t *p = ring_part(&off); return esp_partition_write(p, off, b, n) == ESP_OK; }
static bool part_erase(void *c, uint32_t off) { const esp_partition_t *p = ring_part(&off); return esp_partition_erase_range(p, off, FLOG_SECT) == ESP_OK; }

/* The slot's sector 0: ring sectors in it count from min_seq on. An update or an app image written over the
 * slot destroys it, so what the slot held before is never taken for lines. */
#define EXT_MAGIC "BLOGEXT1"
typedef struct { char magic[8]; uint32_t min_seq, check; } ext_mark_t;     /* check: ~min_seq */

static const char *ext_attach(void)                 /* NULL: the ring now reaches into the slot, else why not */
{
#ifdef CONFIG_LOGGER_V2X_CAPTURE
    return "the free firmware slot holds the pcap";
#else
    const esp_partition_t *run = esp_ota_get_running_partition();
    ext_part = esp_ota_get_next_update_partition(NULL);
    if (!ext_part || ext_part->address == run->address) return "no free firmware slot";
    esp_ota_img_states_t st;                         /* fails after a USB flash without otadata entry: fine */
    if (esp_ota_get_state_partition(run, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) return "new firmware not confirmed yet";
    uint32_t nbuf = flog.nsect;
    ext_mark_t m;
    if (esp_partition_read(ext_part, 0, &m, sizeof m) != ESP_OK) return "cannot read the free slot";
    if (memcmp(m.magic, EXT_MAGIC, sizeof m.magic) || m.check != ~m.min_seq) {
        flog_scan(&flog);                            /* "buf" alone: everything in the slot is older than what comes */
        uint32_t max = 0;
        for (uint32_t s = 0; s < nbuf; s++) if (flog.seq[s] > max) max = flog.seq[s];
        m.min_seq = max + 1; m.check = ~m.min_seq;
        memcpy(m.magic, EXT_MAGIC, sizeof m.magic);
        if (esp_partition_erase_range(ext_part, 0, FLOG_SECT) != ESP_OK || esp_partition_write(ext_part, 0, &m, sizeof m) != ESP_OK)
            return "cannot write the free slot";
    }
    flog.ext_first = nbuf; flog.ext_min_seq = m.min_seq;
    flog.nsect = nbuf + ext_part->size / FLOG_SECT - 1;
    return NULL;
#endif
}

void flashbuf_init(void)
{
    sync_load();
    dict_id = pk_dict_id();                      /* builds the field list before two tasks use it */
    buf_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x40, "buf");
    if (!buf_part) { ESP_LOGW(TAG, "no flash buffer in the partition table (flash once over USB): the last minutes wait in RAM"); return; }
    flog = (flog_t){ .read = part_read, .write = part_write, .erase = part_erase, .nsect = buf_part->size / FLOG_SECT };
    const char *why = ext_attach();
    flog_scan(&flog);
    unsigned kb = (unsigned)(buf_part->size / 1024), n = (unsigned)flog_waiting(&flog);
    if (why) ESP_LOGW(TAG, "flash buffer: %u kB only (%s), %u lines waiting", kb, why, n);
    else ESP_LOGI(TAG, "flash buffer: %u kB + %u kB in %s, %u lines waiting",
                  kb, (unsigned)((flog.nsect - flog.ext_first) * FLOG_SECT / 1024), ext_part->label, n);
}

const char *storage_release_ota_slot(void)
{
    if (storage_has_card() || !buf_part) return NULL;              /* no ring in use, and `flog` shares its memory with the card upload */
    const char *why = NULL;
    xSemaphoreTake(storage_mtx, portMAX_DELAY);
    if (flog.ext_first) {
        for (uint32_t s = flog.ext_first; s < flog.nsect; s++)
            if (flog.unsent[s]) why = "data not uploaded yet - upload first (Logger tab, Upload now)";
        if (!why) {
            /* All sent. Their headers go too: an update that stops before it reaches them would bring them back
             * with numbers that the sectors written to "buf" from now on use again. */
            static const uint32_t none = 0;
            for (uint32_t s = flog.ext_first; s < flog.nsect && !why; s++)
                if (flog.seq[s] && !flog.write(flog.ctx, s * FLOG_SECT, &none, sizeof none)) why = "cannot clear the update slot";
            if (!why) {
                if (flog.cur >= (int)flog.ext_first) flog.cur = -1;
                flog.nsect = flog.ext_first;
                flog.ext_first = 0;
            }
        }
    }
    xSemaphoreGive(storage_mtx);
    return why;
}

static bool flash_put(const char *line)
{
    size_t len = strlen(line);
    if (len + 1 > sizeof storage_mem.x.rec) {
        ESP_LOGW(TAG, "line of %u bytes too long for the flash buffer, dropped (%u since the start)", (unsigned)len, (unsigned)++n_too_long);
        return false;
    }
    size_t n = pk_pack(&storage_mem.x.wr, line, storage_mem.x.rec, sizeof storage_mem.x.rec);
    if (n && n > flog_room(&flog, storage_epoch)) {
        uint32_t dropped;
        if (!flog_open(&flog, storage_epoch, dict_id, &dropped)) { ESP_LOGE(TAG, "flash buffer: no sector to write"); return false; }
        storage_lost_lines += dropped;
        if (dropped) ESP_LOGW(TAG, "flash buffer full: %u oldest lines dropped", (unsigned)dropped);
        pk_reset(&storage_mem.x.wr);                     /* a sector is read on its own: start without values before */
        n = pk_pack(&storage_mem.x.wr, line, storage_mem.x.rec, sizeof storage_mem.x.rec);
    }
    if (!n) { ESP_LOGW(TAG, "line not stored: %.40s", line); return false; }
    return flog_append(&flog, storage_mem.x.rec, n);
}

/* Sends the RAM lines oldest first. The lock is not held while posting: rounds keep arriving, and a
 * full buffer may drop lines meanwhile, which ram.gone accounts for. */
static bool ram_upload(const char *vtag, post_fn post, void *ctx)
{
    sync_pt_t *pts = storage_mem.r.clk.pts;
    for (;;) {
        xSemaphoreTake(storage_mtx, portMAX_DELAY);
        bool empty = ram.len == 0;
        size_t np = sync_list_points(syncs, nsyncs, storage_epoch, pts, NSYNC);
        uint64_t base = ram.gone;
        size_t used = 0, bl = 0;
        while (np && used < ram.len) {
            const char *l = ram.buf + used;
            size_t ll = (size_t)((const char *)memchr(l, '\n', ram.len - used) - l);
            if (bl && bl + ll + 128 > RAM_BATCH) break;         /* 128: table, vehicle tag, timestamp */
            bl += line_to_lp(l, vtag, pts, np, storage_mem.r.batch + bl, RAM_BATCH - bl);
            used += ll + 1;
        }
        xSemaphoreGive(storage_mtx);
        if (!used) return empty;                 /* not empty: no clock reference yet, try again later */
        if (bl && !post(storage_mem.r.batch, bl, ctx)) return false;
        xSemaphoreTake(storage_mtx, portMAX_DELAY);
        ring_drop(&ram, base + used);
        xSemaphoreGive(storage_mtx);
    }
}

static bool up_flush(up_t *u)
{
    if (u->bl && !u->post(storage_mem.x.batch, u->bl, u->pctx)) return false;
    xSemaphoreTake(storage_mtx, portMAX_DELAY);
    for (size_t i = 0; i < u->n; i++) flog_mark(&flog, u->s, u->seq, u->offs[i]);
    xSemaphoreGive(storage_mtx);
    u->bl = 0; u->n = 0;
    return true;
}

static void up_rec(void *ctx, uint32_t off, bool waiting, const uint8_t *rec, size_t n)
{
    up_t *u = ctx;
    if (u->failed) return;
    size_t l = u->drop ? 0 : pk_unpack(&storage_mem.x.rd, rec, n, storage_mem.x.line, sizeof storage_mem.x.line);
    if (!u->drop && !l) {
        /* the values of everything behind it are unsure now */
        ESP_LOGW(TAG, "flash buffer: unreadable record - rest of the sector dropped");
        u->drop = true;
    }
    if (!waiting) return;
    if ((u->bl && u->bl + l + 128 > RAM_BATCH) || u->n == sizeof u->offs / sizeof u->offs[0]) {
        if (!up_flush(u)) { u->failed = true; return; }
    }
    if (l) u->bl += line_to_lp(storage_mem.x.line, u->vtag, u->pts, u->np, storage_mem.x.batch + u->bl, RAM_BATCH - u->bl);
    u->offs[u->n++] = (uint16_t)off;
}

static bool flash_upload(const char *vtag, post_fn post, void *ctx)
{
    sync_pt_t *pts = storage_mem.x.clk.pts;
    up_t *u = &storage_mem.x.up;
    uint32_t after = 0;
    for (;;) {
        xSemaphoreTake(storage_mtx, portMAX_DELAY);
        int s = flog_next(&flog, after);
        uint32_t seq = s >= 0 ? flog.seq[s] : 0;
        uint16_t epoch = s >= 0 ? flog.epoch[s] : 0;
        bool read = s >= 0 && flog.read(flog.ctx, (uint32_t)s * FLOG_SECT, storage_mem.x.sector, FLOG_SECT);
        size_t np = s >= 0 ? sync_list_points(syncs, nsyncs, epoch, pts, NSYNC) : 0;
        xSemaphoreGive(storage_mtx);
        if (s < 0) return true;
        if (!read) return false;
        after = seq;
        *u = (up_t){ .vtag = vtag, .post = post, .pctx = ctx, .pts = pts, .np = np, .s = s, .seq = seq };
        uint32_t dict;
        memcpy(&dict, storage_mem.x.sector + 12, sizeof dict);
        if (!np) {
            if (epoch == storage_epoch) return false;            /* not synchronised yet: wait */
            ESP_LOGW(TAG, "flash buffer: power-on %03X never learned the time - its lines are dropped", (unsigned)epoch);
            u->drop = true;
        } else if (dict != dict_id) {
            ESP_LOGW(TAG, "flash buffer: written by firmware with other fields - dropped");
            u->drop = true;
        }
        pk_reset(&storage_mem.x.rd);
        uint32_t hseq; uint16_t hep; uint32_t hdict;
        flog_walk(storage_mem.x.sector, &hseq, &hep, &hdict, up_rec, u);
        if (u->failed || !up_flush(u)) return false;
    }
}

bool flashbuf_put(const char *line)
{
    if (buf_part) return flash_put(line);
    uint32_t before = ram.dropped;
    bool kept = ring_put(&ram, line);
    storage_lost_lines += ram.dropped - before;
    return kept;
}

void flashbuf_new_epoch(void)
{
    /* RAM lines of another power-on have no clock reference here: a recovered trip only reaches the app */
    if (!buf_part && storage_mtx) { xSemaphoreTake(storage_mtx, portMAX_DELAY); ring_drop(&ram, ram.gone + ram.len); xSemaphoreGive(storage_mtx); }
}

bool flashbuf_durable(void) { return buf_part; }

bool flashbuf_pending(void) { return buf_part ? flog_waiting(&flog) > 0 : ram.len > 0; }

int flashbuf_fill_pct(void)
{
    return buf_part ? (int)flog_fill_pct(&flog) : ram.len ? 100 : 0;   /* RAM is lost with the sleep: out at once */
}

bool flashbuf_upload(const char *vtag, post_fn post, void *ctx)
{
    return buf_part ? flash_upload(vtag, post, ctx) : ram_upload(vtag, post, ctx);
}
