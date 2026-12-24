/* The settings: CONFIG.TXT on the card, the same text in NVS without one. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "esp_log.h"
#include "nvs.h"
#include "storage_priv.h"

static const char *TAG = "sd";

#define CFG_FILE MNT "/CONFIG.TXT"
#define CFG_NEW MNT "/CONFIG.NEW"
#define CFG_BAK MNT "/CONFIG.BAK"
#define CFG_CAP 8192

/* The settings as text: CONFIG.TXT on the card, or the .BAK of an interrupted save. Without a card
 * (a test set-up of only the Zero and a transceiver) the same text lives in NVS, written by the app. */
static bool cfg_text_read(char *buf, size_t *len)
{
    size_t n = 0; bool found = false;
    if (storage_has_card()) {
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
    if (!old || !out || !storage_mtx) goto done;
    xSemaphoreTake(storage_mtx, portMAX_DELAY);
    size_t got;
    cfg_text_read(old, &got);
    size_t n = got < CFG_CAP - 1 ? cfg_rewrite(c, old, out, CFG_CAP) : 0;     /* a text this long would be cut: leave it */
    FILE *f;
    if (!storage_has_card()) ok = (n || !got) && cfg_nvs_write(out, n);       /* nothing written from nothing: all defaults */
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
    xSemaphoreGive(storage_mtx);
done:
    free(old); free(out);
    ESP_LOGI(TAG, "settings %s %s", ok ? "saved to" : "NOT saved to", storage_has_card() ? "CONFIG.TXT" : "NVS (no card)");
    return ok;
}
