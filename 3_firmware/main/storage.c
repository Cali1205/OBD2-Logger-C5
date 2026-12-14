/* microSD: switched supply, FAT, the log files and their upload cursor.
 *
 * Files (8.3 names, so FAT long-name support is not needed):
 *   /sd/CONFIG.TXT          settings, key=value
 *   /sd/LOG/EEESSSSS.LOG    stored lines; EEE = epoch (hex), SSSSS = running number (hex)
 *   /sd/SYNC.CSV            epoch,device_ms,utc_ms - where the device clock met real time
 *   /sd/CURSOR.TXT          how far the oldest file has been uploaded
 * An epoch is one stretch of uninterrupted supply; the device clock restarts with each.
 * Without a card the lines wait in RAM for the next upload (about 18 kB, a few minutes of driving);
 * a sleep or power loss loses what has not gone out. With a "buf" partition they go to flash instead. */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "driver/gpio.h"
#include "driver/sdspi_host.h"
#include "driver/spi_common.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "sdmmc_cmd.h"
#include "board.h"
#include "logger.h"

#define MNT "/sd"
#define LOGDIR MNT "/LOG"
#define ROTATE_BYTES (256 * 1024)
#define MAX_FILES 64
#define MAX_SYNC 96
#define LINE_MAX_LEN 6000
#define BATCH_BYTES 12000

static const char *TAG = "sd";
static sdmmc_card_t *card;
static SemaphoreHandle_t mtx;
static FILE *logf;
static char open_name[16];
static uint32_t cur_epoch, next_seq;
static bool seq_known;
static size_t log_size;
static void nocard_init(void);

bool storage_mount(void)
{
    if (card) return true;
    if (!mtx) mtx = xSemaphoreCreateMutex();
    gpio_set_level(PIN_SD_EN, 0);                       /* R7/C10 ramp the gate: give the card time */
    vTaskDelay(pdMS_TO_TICKS(150));
    spi_bus_config_t bus = { .mosi_io_num = PIN_SD_MOSI, .miso_io_num = PIN_SD_MISO, .sclk_io_num = PIN_SD_CLK,
                             .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = 4000 };
    esp_err_t be = spi_bus_initialize(SPI2_HOST, &bus, SDSPI_DEFAULT_DMA);
    if (be != ESP_OK && be != ESP_ERR_INVALID_STATE) { gpio_set_level(PIN_SD_EN, 1); return false; }   /* INVALID_STATE: already set up */
    /* the board has pull-ups on DAT1/DAT2 only */
    gpio_set_pull_mode(PIN_SD_MISO, GPIO_PULLUP_ONLY);
    gpio_set_pull_mode(PIN_SD_MOSI, GPIO_PULLUP_ONLY);
    gpio_set_pull_mode(PIN_SD_CS, GPIO_PULLUP_ONLY);
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI2_HOST;
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.gpio_cs = PIN_SD_CS;
    slot.host_id = SPI2_HOST;
    esp_vfs_fat_mount_config_t m = { .format_if_mount_failed = false, .max_files = 4, .allocation_unit_size = 16 * 1024 };
    if (esp_vfs_fat_sdspi_mount(MNT, &host, &slot, &m, &card) != ESP_OK) {
        ESP_LOGE(TAG, "no card or no FAT file system");
        card = NULL;
        spi_bus_free(SPI2_HOST);
        gpio_set_level(PIN_SD_EN, 1);
        nocard_init();
        return false;
    }
    mkdir(LOGDIR, 0775);
    return true;
}

void storage_unmount(void)
{
    if (!card) return;
    xSemaphoreTake(mtx, portMAX_DELAY);
    if (logf) { fclose(logf); logf = NULL; }
    esp_vfs_fat_sdcard_unmount(MNT, card);
    card = NULL;
    spi_bus_free(SPI2_HOST);
    /* no pin may feed the unpowered card through its protection diodes */
    const int pins[] = { PIN_SD_MOSI, PIN_SD_MISO, PIN_SD_CLK, PIN_SD_CS };
    for (size_t i = 0; i < sizeof pins / sizeof pins[0]; i++) { gpio_reset_pin(pins[i]); gpio_set_pull_mode(pins[i], GPIO_FLOATING); }
    gpio_set_level(PIN_SD_EN, 1);
    xSemaphoreGive(mtx);
}

#define CFG_FILE MNT "/CONFIG.TXT"
#define CFG_NEW MNT "/CONFIG.NEW"
#define CFG_BAK MNT "/CONFIG.BAK"
#define CFG_CAP 8192

/* The settings as text: CONFIG.TXT on the card, or the .BAK of an interrupted save. Without a card
 * (a test set-up of only the Zero and a transceiver) the same text lives in NVS, written by the app. */
static bool cfg_text_read(char *buf, size_t *len)
{
    size_t n = 0; bool found = false;
    if (card) {
        FILE *f = fopen(CFG_FILE, "r");
        if (!f && (f = fopen(CFG_BAK, "r"))) ESP_LOGW(TAG, "CONFIG.TXT missing - using CONFIG.BAK from an interrupted save");
        if (f) { n = fread(buf, 1, CFG_CAP - 1, f); fclose(f); found = true; }
    } else {
        nvs_handle_t h; size_t l = CFG_CAP - 1;
        if (nvs_open("logger", NVS_READONLY, &h) == ESP_OK) {
            if (nvs_get_blob(h, "config", buf, &l) == ESP_OK) { n = l; found = true; }
            nvs_close(h);
        }
    }
    buf[n] = 0;
    *len = n;
    return found;
}

static bool cfg_nvs_write(const char *text, size_t n)
{
    nvs_handle_t h;
    if (nvs_open("logger", NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t e = n ? nvs_set_blob(h, "config", text, n) : nvs_erase_key(h, "config");
    bool ok = (e == ESP_OK || e == ESP_ERR_NVS_NOT_FOUND) && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

bool storage_load_config(cfg_t *c)
{
    char *text = malloc(CFG_CAP);
    size_t n;
    bool found = text && cfg_text_read(text, &n);
    if (found && n == CFG_CAP - 1) ESP_LOGW(TAG, "settings longer than %d bytes - the rest is ignored", CFG_CAP - 1);
    for (char *save, *l = found ? strtok_r(text, "\n", &save) : NULL; l; l = strtok_r(NULL, "\n", &save))
        if (!cfg_line(c, l)) ESP_LOGW(TAG, "settings: line not understood or value out of range: %.40s", l);
    free(text);
    return found;
}

bool storage_save_config(const cfg_t *c)
{
    char *old = malloc(CFG_CAP), *out = malloc(CFG_CAP);
    bool ok = false;
    if (!old || !out || !mtx) goto done;
    xSemaphoreTake(mtx, portMAX_DELAY);
    size_t got;
    cfg_text_read(old, &got);
    size_t n = got < CFG_CAP - 1 ? cfg_rewrite(c, old, out, CFG_CAP) : 0;     /* a text this long would be cut: leave it */
    FILE *f;
    if (!card) ok = (n || !got) && cfg_nvs_write(out, n);       /* nothing written from nothing: all defaults */
    /* never a moment without a readable file: new beside old, old to .BAK, new in place */
    else if (n && (f = fopen(CFG_NEW, "w"))) {
        ok = fwrite(out, 1, n, f) == n;
        ok = fflush(f) == 0 && fsync(fileno(f)) == 0 && ok;
        fclose(f);
        if (ok) {
            unlink(CFG_BAK);
            rename(CFG_FILE, CFG_BAK);
            ok = rename(CFG_NEW, CFG_FILE) == 0;
        }
    }
    xSemaphoreGive(mtx);
done:
    free(old); free(out);
    ESP_LOGI(TAG, "settings %s %s", ok ? "saved to" : "NOT saved to", card ? "CONFIG.TXT" : "NVS (no card)");
    return ok;
}

bool storage_has_card(void) { return card != NULL; }

/* ------------------------------------------------------------------ without a card
 * The lines go packed into the flash partition "buf" (flog_t, store.c) and survive sleep and power loss.
 * The ring goes on into the firmware slot that is not running; an update takes it back once it is empty.
 * A logger whose partition table predates "buf" (updated over the air only) keeps them in RAM instead.
 * The card is there for a whole power-on or not at all, so the file upload's buffers hold all of this
 * when it is not: no memory to spare on this chip (no PSRAM, WLAN and Bluetooth running). */
#define RAM_BATCH 6000
#define REC_MAX 3000                            /* a stored line; a full round is about 2 kB */
#define NSYNC 24
typedef struct { uint16_t epoch; int64_t dev, utc; } nsync_t;

/* One sector of the flash buffer on its way out: every record is unpacked (the next may refer to its
 * values), the waiting ones go into the batch, and are marked once the batch is through. */
typedef struct {
    const char *vtag; post_fn post; void *pctx;
    const sync_pt_t *pts; size_t np;
    int s; uint32_t seq;
    size_t bl, n;
    uint16_t offs[256];                         /* a record is at least 16 bytes */
    bool drop, failed;
} up_t;

/* Clock references of the card-less modes, the same first member of r and x so both see them */
typedef struct {
    nsync_t syncs[NSYNC];                       /* also in NVS: lines may wait across power-ons */
    size_t nsyncs;
    sync_pt_t pts[NSYNC];
} clk_t;

static union {
    struct { char line[LINE_MAX_LEN], batch[BATCH_BYTES + LINE_MAX_LEN + 128]; } f;
    struct { clk_t clk; char lines[LINE_MAX_LEN + BATCH_BYTES + 128 - sizeof(clk_t)], batch[RAM_BATCH]; } r;
    struct {
        clk_t clk;
        flog_t flog;
        up_t up;
        pk_state_t wr, rd;
        uint8_t rec[REC_MAX], sector[FLOG_SECT];
        char line[REC_MAX], batch[RAM_BATCH];
    } x;
} mem;
/* the flash buffer may take 4 kB on top: its ring over "buf" and the free slot needs 8 bytes a sector */
_Static_assert(sizeof mem.x <= sizeof mem.f + 4096 && sizeof mem.r <= sizeof mem.f, "RAM of the card-less modes");
#define flog mem.x.flog
#define syncs mem.x.clk.syncs
#define nsyncs mem.x.clk.nsyncs
static ring_t ram = { mem.r.lines, sizeof mem.r.lines, 0, 0 };
static const esp_partition_t *buf_part, *ext_part;
static uint32_t dict_id;

static void sync_load(void)
{
    nvs_handle_t h;
    size_t len = sizeof syncs;
    nsyncs = 0;
    if (nvs_open("logger", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_blob(h, "sync", syncs, &len) == ESP_OK) nsyncs = len / sizeof syncs[0];
    nvs_close(h);
}

static void sync_add(uint16_t epoch, int64_t dev, int64_t utc)
{
    if (nsyncs && syncs[nsyncs - 1].epoch == epoch && dev <= syncs[nsyncs - 1].dev) return;
    if (nsyncs == NSYNC) {
        /* the epoch with the most points gives up its second one: its first and newest stay */
        size_t first = 0, most = 0, drop = 0;
        for (size_t i = 0; i < nsyncs; i++) {
            size_t c = 0;
            for (size_t j = 0; j < nsyncs; j++) c += syncs[j].epoch == syncs[i].epoch;
            if (c > most) { most = c; first = i; }
        }
        for (size_t j = first + 1; most > 1 && j < nsyncs; j++) if (syncs[j].epoch == syncs[first].epoch) { drop = j; break; }
        memmove(syncs + drop, syncs + drop + 1, (nsyncs - drop - 1) * sizeof syncs[0]);
        nsyncs--;
    }
    syncs[nsyncs++] = (nsync_t){ epoch, dev, utc };
    nvs_handle_t h;
    if (nvs_open("logger", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "sync", syncs, nsyncs * sizeof syncs[0]);
    nvs_commit(h);
    nvs_close(h);
}

static size_t sync_points(uint16_t epoch, sync_pt_t *p, size_t max)
{
    size_t n = 0;
    for (size_t i = 0; i < nsyncs && n < max; i++)
        if (syncs[i].epoch == epoch && (!n || syncs[i].dev > p[n - 1].dev_ms)) p[n++] = (sync_pt_t){ syncs[i].dev, syncs[i].utc };
    return n;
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

static void nocard_init(void)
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
    if (card || !buf_part) return NULL;              /* no ring in use, and `flog` shares its memory with the card upload */
    const char *why = NULL;
    xSemaphoreTake(mtx, portMAX_DELAY);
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
    xSemaphoreGive(mtx);
    return why;
}

static bool flash_put(const char *line)
{
    if (strlen(line) + 1 > sizeof mem.x.rec) return false;
    size_t n = pk_pack(&mem.x.wr, line, mem.x.rec, sizeof mem.x.rec);
    if (n && n > flog_room(&flog, cur_epoch)) {
        uint32_t dropped;
        if (!flog_open(&flog, cur_epoch, dict_id, &dropped)) { ESP_LOGE(TAG, "flash buffer: no sector to write"); return false; }
        if (dropped) ESP_LOGW(TAG, "flash buffer full: %u oldest lines dropped", (unsigned)dropped);
        pk_reset(&mem.x.wr);                     /* a sector is read on its own: start without values before */
        n = pk_pack(&mem.x.wr, line, mem.x.rec, sizeof mem.x.rec);
    }
    if (!n) { ESP_LOGW(TAG, "line not stored: %.40s", line); return false; }
    return flog_append(&flog, mem.x.rec, n);
}

void storage_set_epoch(uint32_t epoch)
{
    cur_epoch = epoch & 0xFFF; seq_known = false;
    /* RAM lines of another power-on have no clock reference here: a recovered trip only reaches the app */
    if (!card && !buf_part && mtx) { xSemaphoreTake(mtx, portMAX_DELAY); ring_drop(&ram, ram.gone + ram.len); xSemaphoreGive(mtx); }
}

bool storage_durable(void) { return card || buf_part; }

static bool is_log(const char *n) { size_t l = strlen(n); return l == 12 && !strcasecmp(n + 8, ".LOG"); }

static void find_seq(void)
{
    char prefix[4];
    snprintf(prefix, sizeof prefix, "%03X", (unsigned)cur_epoch);
    uint32_t max = 0; bool any = false;
    DIR *d = opendir(LOGDIR);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            if (strlen(e->d_name) != 12 || strncasecmp(e->d_name, prefix, 3)) continue;
            char num[6]; memcpy(num, e->d_name + 3, 5); num[5] = 0;
            uint32_t s = strtoul(num, NULL, 16);
            if (!any || s > max) max = s;
            any = true;
        }
        closedir(d);
    }
    next_seq = any ? max + 1 : 0;
    seq_known = true;
}

bool storage_append(const char *line)
{
    if (!card) {
        if (!mtx) return false;
        xSemaphoreTake(mtx, portMAX_DELAY);
        bool kept = buf_part ? flash_put(line) : ring_put(&ram, line);
        xSemaphoreGive(mtx);
        return kept;
    }
    bool ok = false;
    xSemaphoreTake(mtx, portMAX_DELAY);
    if (!logf) {
        if (!seq_known) find_seq();
        snprintf(open_name, sizeof open_name, "%03X%05X.LOG", (unsigned)cur_epoch, (unsigned)(next_seq & 0xFFFFF));
        char path[40];
        snprintf(path, sizeof path, LOGDIR "/%s", open_name);
        logf = fopen(path, "a");
        log_size = 0;
        if (logf) next_seq++;
    }
    if (logf) {
        int w = fprintf(logf, "%s\n", line);
        ok = w > 0 && fflush(logf) == 0;
        fsync(fileno(logf));
        if (w > 0) log_size += (size_t)w;
        if (log_size > ROTATE_BYTES || !ok) { fclose(logf); logf = NULL; }
    }
    xSemaphoreGive(mtx);
    return ok;
}

void storage_rotate(void)
{
    if (!mtx) return;
    xSemaphoreTake(mtx, portMAX_DELAY);
    if (logf) { fclose(logf); logf = NULL; }
    xSemaphoreGive(mtx);
}

static int cmp_name(const void *a, const void *b) { return strcasecmp((const char *)a, (const char *)b); }

static int closed_files(char names[][16], int max)
{
    int n = 0;
    xSemaphoreTake(mtx, portMAX_DELAY);
    DIR *d = opendir(LOGDIR);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) && n < max) {
            if (!is_log(e->d_name)) continue;
            if (logf && !strcasecmp(e->d_name, open_name)) continue;
            strlcpy(names[n++], e->d_name, 16);
        }
        closedir(d);
    }
    xSemaphoreGive(mtx);
    qsort(names, n, 16, cmp_name);
    return n;
}

bool storage_pending(void)
{
    char names[1][16];                           /* local: the app's status asks from another task */
    return card ? closed_files(names, 1) > 0 : buf_part ? flog_waiting(&flog) > 0 : ram.len > 0;
}

int storage_fill_pct(void)
{
    return card ? 0 : buf_part ? (int)flog_fill_pct(&flog) : ram.len ? 100 : 0;   /* RAM is lost with the sleep: out at once */
}

void storage_add_sync(uint32_t epoch, int64_t dev, int64_t utc)
{
    if (!card) {
        if (!mtx) return;
        xSemaphoreTake(mtx, portMAX_DELAY);
        sync_add(epoch & 0xFFF, dev, utc);
        xSemaphoreGive(mtx);
        return;
    }
    FILE *f = fopen(MNT "/SYNC.CSV", "a");
    if (!f) return;
    fprintf(f, "%03X,%lld,%lld\n", (unsigned)(epoch & 0xFFF), (long long)dev, (long long)utc);
    fclose(f);
}

/* the sync points of one epoch, oldest first; if there are too many, the first and the newest stay */
static size_t load_sync(uint32_t epoch, sync_pt_t *p, size_t max)
{
    FILE *f = fopen(MNT "/SYNC.CSV", "r");
    if (!f) return 0;
    char line[64]; size_t n = 0;
    while (fgets(line, sizeof line, f)) {
        unsigned e; long long d, u;
        if (sscanf(line, "%x,%lld,%lld", &e, &d, &u) != 3 || e != epoch) continue;
        if (n && d <= p[n - 1].dev_ms) continue;          /* keeps the list strictly ascending */
        if (n == max) { memmove(p + 1, p + 2, (max - 2) * sizeof *p); n--; }
        p[n].dev_ms = d; p[n].utc_ms = u; n++;
    }
    fclose(f);
    return n;
}

static void rename_ext(const char *name, const char *ext)
{
    char from[40], to[40];
    snprintf(from, sizeof from, LOGDIR "/%s", name);
    snprintf(to, sizeof to, LOGDIR "/%.8s.%s", name, ext);
    unlink(to);
    rename(from, to);
}

/* Sends the RAM lines oldest first. The lock is not held while posting: rounds keep arriving, and a
 * full buffer may drop lines meanwhile, which ram.gone accounts for. */
static bool ram_upload(const char *vtag, post_fn post, void *ctx)
{
    sync_pt_t *pts = mem.r.clk.pts;
    for (;;) {
        xSemaphoreTake(mtx, portMAX_DELAY);
        bool empty = ram.len == 0;
        size_t np = sync_points(cur_epoch, pts, NSYNC);
        uint64_t base = ram.gone;
        size_t used = 0, bl = 0;
        while (np && used < ram.len) {
            const char *l = ram.buf + used;
            size_t ll = (size_t)((const char *)memchr(l, '\n', ram.len - used) - l);
            if (bl && bl + ll + 128 > RAM_BATCH) break;         /* 128: table, vehicle tag, timestamp */
            bl += line_to_lp(l, vtag, pts, np, mem.r.batch + bl, RAM_BATCH - bl);
            used += ll + 1;
        }
        xSemaphoreGive(mtx);
        if (!used) return empty;                 /* not empty: no clock reference yet, try again later */
        if (bl && !post(mem.r.batch, bl, ctx)) return false;
        xSemaphoreTake(mtx, portMAX_DELAY);
        ring_drop(&ram, base + used);
        xSemaphoreGive(mtx);
    }
}

static bool up_flush(up_t *u)
{
    if (u->bl && !u->post(mem.x.batch, u->bl, u->pctx)) return false;
    xSemaphoreTake(mtx, portMAX_DELAY);
    for (size_t i = 0; i < u->n; i++) flog_mark(&flog, u->s, u->seq, u->offs[i]);
    xSemaphoreGive(mtx);
    u->bl = 0; u->n = 0;
    return true;
}

static void up_rec(void *ctx, uint32_t off, bool waiting, const uint8_t *rec, size_t n)
{
    up_t *u = ctx;
    if (u->failed) return;
    size_t l = u->drop ? 0 : pk_unpack(&mem.x.rd, rec, n, mem.x.line, sizeof mem.x.line);
    if (!u->drop && !l) {
        /* the values of everything behind it are unsure now */
        ESP_LOGW(TAG, "flash buffer: unreadable record - rest of the sector dropped");
        u->drop = true;
    }
    if (!waiting) return;
    if ((u->bl && u->bl + l + 128 > RAM_BATCH) || u->n == sizeof u->offs / sizeof u->offs[0]) {
        if (!up_flush(u)) { u->failed = true; return; }
    }
    if (l) u->bl += line_to_lp(mem.x.line, u->vtag, u->pts, u->np, mem.x.batch + u->bl, RAM_BATCH - u->bl);
    u->offs[u->n++] = (uint16_t)off;
}

static bool flash_upload(const char *vtag, post_fn post, void *ctx)
{
    sync_pt_t *pts = mem.x.clk.pts;
    up_t *u = &mem.x.up;
    uint32_t after = 0;
    for (;;) {
        xSemaphoreTake(mtx, portMAX_DELAY);
        int s = flog_next(&flog, after);
        uint32_t seq = s >= 0 ? flog.seq[s] : 0;
        uint16_t epoch = s >= 0 ? flog.epoch[s] : 0;
        bool read = s >= 0 && flog.read(flog.ctx, (uint32_t)s * FLOG_SECT, mem.x.sector, FLOG_SECT);
        size_t np = s >= 0 ? sync_points(epoch, pts, NSYNC) : 0;
        xSemaphoreGive(mtx);
        if (s < 0) return true;
        if (!read) return false;
        after = seq;
        *u = (up_t){ .vtag = vtag, .post = post, .pctx = ctx, .pts = pts, .np = np, .s = s, .seq = seq };
        uint32_t dict;
        memcpy(&dict, mem.x.sector + 12, sizeof dict);
        if (!np) {
            if (epoch == cur_epoch) return false;            /* not synchronised yet: wait */
            ESP_LOGW(TAG, "flash buffer: power-on %03X never learned the time - its lines are dropped", (unsigned)epoch);
            u->drop = true;
        } else if (dict != dict_id) {
            ESP_LOGW(TAG, "flash buffer: written by firmware with other fields - dropped");
            u->drop = true;
        }
        pk_reset(&mem.x.rd);
        uint32_t hseq; uint16_t hep; uint32_t hdict;
        flog_walk(mem.x.sector, &hseq, &hep, &hdict, up_rec, u);
        if (u->failed || !up_flush(u)) return false;
    }
}

bool storage_upload(const cfg_t *c, post_fn post, void *ctx)
{
    static char names[MAX_FILES][16];
    static sync_pt_t pts[MAX_SYNC];
    char *line = mem.f.line, *batch = mem.f.batch;
    char vtag[80];
    lp_escape_tag(vtag, sizeof vtag, c->vehicle);
    if (!card) return mtx && (buf_part ? flash_upload(vtag, post, ctx) : ram_upload(vtag, post, ctx));

    char cur_name[16] = ""; long cur_off = 0;
    FILE *cf = fopen(MNT "/CURSOR.TXT", "r");
    if (cf) { if (fscanf(cf, "%15s %ld", cur_name, &cur_off) != 2) { cur_name[0] = 0; cur_off = 0; } fclose(cf); }

    int n = closed_files(names, MAX_FILES);
    for (int i = 0; i < n; i++) {
        char hex[4]; memcpy(hex, names[i], 3); hex[3] = 0;
        uint32_t epoch = strtoul(hex, NULL, 16);
        size_t np = load_sync(epoch, pts, MAX_SYNC);
        if (np == 0) {
            if (epoch == cur_epoch) return false;        /* our own epoch: the caller has not synchronised yet */
            ESP_LOGW(TAG, "%s: no time reference for this epoch - set aside as .ORP", names[i]);
            rename_ext(names[i], "ORP");
            continue;
        }
        char path[40];
        snprintf(path, sizeof path, LOGDIR "/%.15s", names[i]);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        if (!strcasecmp(cur_name, names[i]) && cur_off > 0) fseek(f, cur_off, SEEK_SET);
        size_t bl = 0; bool eof = false;
        while (!eof) {
            if (!fgets(line, sizeof mem.f.line, f)) eof = true;
            else {
                size_t ll = strlen(line);
                if (ll && line[ll - 1] != '\n' && !feof(f)) {         /* over-long line: skip its rest */
                    int ch; while ((ch = fgetc(f)) != EOF && ch != '\n') { }
                } else {
                    bl += line_to_lp(line, vtag, pts, np, batch + bl, sizeof mem.f.batch - bl);
                }
            }
            if (bl >= BATCH_BYTES || (eof && bl)) {
                if (!post(batch, bl, ctx)) { fclose(f); return false; }
                bl = 0;
                long off = ftell(f);
                cf = fopen(MNT "/CURSOR.TXT", "w");
                if (cf) { fprintf(cf, "%s %ld\n", names[i], off); fclose(cf); }
            }
        }
        fclose(f);
        if (c->keep_files) rename_ext(names[i], "DON"); else unlink(path);
        unlink(MNT "/CURSOR.TXT");
        cur_name[0] = 0;
    }
    return true;
}
