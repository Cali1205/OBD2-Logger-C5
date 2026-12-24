/* With a card: the log files, their upload cursor and the clock references (layout: storage.c). */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "esp_log.h"
#include "storage_priv.h"

#define ROTATE_BYTES (256 * 1024)
#define MAX_FILES 64

static const char *TAG = "sd";
static FILE *logf;
static char open_name[16];
static uint32_t next_seq;
static bool seq_known;
static size_t log_size;

static bool is_log(const char *n) { size_t l = strlen(n); return l == 12 && !strcasecmp(n + 8, ".LOG"); }

static void find_seq(void)
{
    char prefix[4];
    snprintf(prefix, sizeof prefix, "%03X", (unsigned)storage_epoch);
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

bool sdlog_append(const char *line)
{
    bool ok = false;
    xSemaphoreTake(storage_mtx, portMAX_DELAY);
    if (!logf) {
        if (!seq_known) find_seq();
        snprintf(open_name, sizeof open_name, "%03X%05X.LOG", (unsigned)storage_epoch, (unsigned)(next_seq & 0xFFFFF));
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
    xSemaphoreGive(storage_mtx);
    return ok;
}

void sdlog_close(void)
{
    if (logf) { fclose(logf); logf = NULL; }
}

void sdlog_new_epoch(void) { seq_known = false; }

static int cmp_name(const void *a, const void *b) { return strcasecmp((const char *)a, (const char *)b); }

static int closed_files(char names[][16], int max)
{
    int n = 0;
    xSemaphoreTake(storage_mtx, portMAX_DELAY);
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
    xSemaphoreGive(storage_mtx);
    qsort(names, n, 16, cmp_name);
    return n;
}

bool sdlog_pending(void)
{
    char names[1][16];                           /* local: the app's status asks from another task */
    return closed_files(names, 1) > 0;
}

void sdlog_add_sync(uint32_t epoch, int64_t dev, int64_t utc)
{
    FILE *f;
    if ((f = fopen(MNT "/SYNC.CSV", "a"))) {
        fprintf(f, "%03X,%lld,%lld\n", (unsigned)(epoch & 0xFFF), (long long)dev, (long long)utc);
        fclose(f);
    }
}

/* the sync points of one epoch, oldest first; if there are too many, the first and the newest stay */
static size_t load_sync(uint32_t epoch, sync_pt_t *p, size_t max)
{
    size_t n = 0;
    xSemaphoreTake(storage_mtx, portMAX_DELAY);
    FILE *f = fopen(MNT "/SYNC.CSV", "r");
    if (f) {
        char line[64];
        while (fgets(line, sizeof line, f)) n = sync_pt_line(p, n, max, epoch, line);
        fclose(f);
    }
    xSemaphoreGive(storage_mtx);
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

bool sdlog_upload(const cfg_t *c, const char *vtag, post_fn post, void *ctx)
{
    static char names[MAX_FILES][16];
    static sync_pt_t pts[MAX_SYNC];
    char *line = storage_mem.f.line, *batch = storage_mem.f.batch;

    char cur_name[16] = ""; long cur_off = 0;
    FILE *cf = fopen(MNT "/CURSOR.TXT", "r");
    if (cf) { if (fscanf(cf, "%15s %ld", cur_name, &cur_off) != 2) { cur_name[0] = 0; cur_off = 0; } fclose(cf); }

    int n = closed_files(names, MAX_FILES);
    for (int i = 0; i < n; i++) {
        char hex[4]; memcpy(hex, names[i], 3); hex[3] = 0;
        uint32_t epoch = strtoul(hex, NULL, 16);
        size_t np = load_sync(epoch, pts, MAX_SYNC);
        if (np == 0) {
            if (epoch == storage_epoch) return false;        /* our own epoch: the caller has not synchronised yet */
            ESP_LOGW(TAG, "%s: no time reference for this epoch - set aside as .ORP", names[i]);
            rename_ext(names[i], "ORP");
            continue;
        }
        char path[40];
        snprintf(path, sizeof path, LOGDIR "/%.15s", names[i]);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        if (!strcasecmp(cur_name, names[i]) && cur_off > 0) fseek(f, cur_off, SEEK_SET);
        size_t bl = 0; bool eof = false, unreadable = false;
        while (!eof) {
            if (!fgets(line, sizeof storage_mem.f.line, f)) eof = true;
            else {
                size_t ll = strlen(line);
                if (ll && line[ll - 1] != '\n' && !feof(f)) {         /* over-long line: skip its rest */
                    int ch; while ((ch = fgetc(f)) != EOF && ch != '\n') { }
                } else {
                    bl += line_to_lp(line, vtag, pts, np, batch + bl, sizeof storage_mem.f.batch - bl);
                }
            }
            if (ferror(f)) unreadable = eof = true;       /* not the end of the file: what was read goes out, the file stays */
            if (bl >= BATCH_BYTES || (eof && bl)) {
                if (!post(batch, bl, ctx)) { fclose(f); return false; }
                bl = 0;
                long off = ftell(f);
                cf = fopen(MNT "/CURSOR.TXT", "w");
                if (cf) { fprintf(cf, "%s %ld\n", names[i], off); fclose(cf); }
            }
        }
        fclose(f);
        if (unreadable) {
            ESP_LOGE(TAG, "%s: read error - set aside as .BAD", names[i]);
            rename_ext(names[i], "BAD");       /* kept for a PC, and the files behind it still go out */
        } else if (c->keep_files) rename_ext(names[i], "DON"); else unlink(path);
        unlink(MNT "/CURSOR.TXT");
        cur_name[0] = 0;
    }
    return true;
}
