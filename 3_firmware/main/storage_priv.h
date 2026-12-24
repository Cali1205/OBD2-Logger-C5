/* What the files behind the storage_* API (logger.h) share. The card is there for a whole power-on or
 * not at all: storage.c picks sdlog.c (card) or flashbuf.c (none) by storage_has_card(). */
#pragma once
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "logger.h"

#define MNT "/sd"
#define LOGDIR MNT "/LOG"
#define MAX_SYNC 96
#define LINE_MAX_LEN 6000
#define BATCH_BYTES 12000

extern SemaphoreHandle_t storage_mtx;           /* made by the first storage_mount() */
extern uint32_t storage_epoch;                  /* this power-on */
extern uint32_t storage_lost_lines;

#define RAM_BATCH 6000
#define REC_MAX 3000                            /* a stored line; a full round is about 2 kB */
#define NSYNC 24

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

/* One block of RAM for both modes: they exclude each other. Defined, with its size check, in flashbuf.c. */
union storage_mem {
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
};
extern union storage_mem storage_mem;

/* ---- sdlog.c: with a card */
bool sdlog_append(const char *line);
void sdlog_close(void);                         /* storage_mtx held */
void sdlog_new_epoch(void);
bool sdlog_pending(void);
void sdlog_add_sync(uint32_t epoch, int64_t dev, int64_t utc);     /* storage_mtx held */
bool sdlog_upload(const cfg_t *c, const char *vtag, post_fn post, void *ctx);

/* ---- flashbuf.c: without one */
void flashbuf_init(void);
bool flashbuf_put(const char *line);            /* storage_mtx held */
void flashbuf_new_epoch(void);
bool flashbuf_durable(void);
bool flashbuf_pending(void);
int flashbuf_fill_pct(void);
void flashbuf_add_sync(uint16_t epoch, int64_t dev, int64_t utc);  /* storage_mtx held */
bool flashbuf_upload(const char *vtag, post_fn post, void *ctx);
