/* Where the stored lines wait for their upload: on the card, or without one in flash or RAM.
 *
 * Files (8.3 names, so FAT long-name support is not needed):
 *   /sd/CONFIG.TXT          settings, key=value
 *   /sd/LOG/EEESSSSS.LOG    stored lines; EEE = epoch (hex), SSSSS = running number (hex)
 *   /sd/SYNC.CSV            epoch,device_ms,utc_ms - where the device clock met real time
 *   /sd/CURSOR.TXT          how far the oldest file has been uploaded
 * An epoch is one stretch of uninterrupted supply; the device clock restarts with each.
 * Without a card: flashbuf.c. */
#include "storage_priv.h"

uint32_t storage_epoch;

void storage_set_epoch(uint32_t epoch)
{
    storage_epoch = epoch & 0xFFF;
    sdlog_new_epoch();
    if (!storage_has_card()) flashbuf_new_epoch();
}

bool storage_durable(void) { return storage_has_card() || flashbuf_durable(); }

bool storage_append(const char *line)
{
    if (storage_has_card()) return sdlog_append(line);
    if (!storage_mtx) return false;
    xSemaphoreTake(storage_mtx, portMAX_DELAY);
    bool kept = flashbuf_put(line);
    xSemaphoreGive(storage_mtx);
    return kept;
}

void storage_rotate(void)
{
    if (!storage_mtx) return;
    xSemaphoreTake(storage_mtx, portMAX_DELAY);
    sdlog_close();
    xSemaphoreGive(storage_mtx);
}

bool storage_pending(void) { return storage_has_card() ? sdlog_pending() : flashbuf_pending(); }

int storage_fill_pct(void) { return storage_has_card() ? 0 : flashbuf_fill_pct(); }

/* several tasks learn the time (server, car, app) while the upload reads: under the lock */
void storage_add_sync(uint32_t epoch, int64_t dev, int64_t utc)
{
    if (!storage_mtx) return;
    xSemaphoreTake(storage_mtx, portMAX_DELAY);
    if (!storage_has_card()) flashbuf_add_sync(epoch & 0xFFF, dev, utc);
    else sdlog_add_sync(epoch, dev, utc);
    xSemaphoreGive(storage_mtx);
}

bool storage_upload(const cfg_t *c, post_fn post, void *ctx)
{
    char vtag[80];
    lp_escape_tag(vtag, sizeof vtag, c->vehicle);
    if (!storage_has_card()) return storage_mtx && flashbuf_upload(vtag, post, ctx);
    return sdlog_upload(c, vtag, post, ctx);
}
