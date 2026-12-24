/* The request/response exchange on the CAN bus. The ISO-TP and UDS rules themselves are in
 * components/core (tested on a PC); the controller is behind can_drv.h:
 *   can_twai.c     - the chip's own TWAI controller + transceiver (the carrier board, or a transceiver breakout)
 *   can_mcp2515.c  - an MCP2515 module on the SPI bus of the card (breadboard set-up) */
#include <string.h>
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "can_drv.h"
#include "logger.h"

bool candrv_listen_only;
static QueueHandle_t rxq;
static bool up;
static uint8_t pad;          /* fills up request frames */
static isotp_rx_t rx;

#define ANSWER_MS   300      /* first frame of an answer (jolt waits a second on the ELM; the bus itself is fast) */
#define FRAME_MS    150      /* between the frames of a multi-part answer */
#define PENDING_MS  3000     /* after "response pending" */

bool can_start(uint8_t pad_byte)
{
    pad = pad_byte;
    if (up) return true;
    if (!rxq) rxq = xQueueCreate(32, sizeof(can_frame_t));
    up = candrv_start(rxq);
    return up;
}

void can_stop(void)
{
    if (up) candrv_stop();
    up = false;
}

bool can_present(void) { return up || candrv_present(); }

static bool send(const pf_addr_t *a, const uint8_t data[8]) { return candrv_send(a->tx_id, a->ext, data); }

int can_query(const pf_addr_t *a, const uint8_t *req, uint8_t n, const uint8_t **payload, size_t *plen)
{
    if (!up) return Q_TX_FAILED;
    uint8_t out[8];
    can_frame_t f;
    xQueueReset(rxq);
    isotp_rx_reset(&rx);
    isotp_build_single(out, req, n, pad);
    if (!send(a, out)) return Q_TX_FAILED;

    int64_t deadline = esp_timer_get_time() + ANSWER_MS * 1000LL;
    for (;;) {
        int64_t left = deadline - esp_timer_get_time();
        if (left <= 0) return Q_NO_ANSWER;
        if (xQueueReceive(rxq, &f, pdMS_TO_TICKS(left / 1000 + 1)) != pdTRUE) return Q_NO_ANSWER;
        if (f.id != a->rx_id || f.ext != a->ext) continue;
        int r = isotp_rx_feed(&rx, f.d, f.len);
        if (r == ISOTP_SEND_FC) {
            isotp_build_fc(out, pad);
            if (!send(a, out)) return Q_TX_FAILED;
            deadline = esp_timer_get_time() + FRAME_MS * 1000LL;
        } else if (r == ISOTP_MORE) {
            if (rx.active) deadline = esp_timer_get_time() + FRAME_MS * 1000LL;
        } else if (r == ISOTP_ERR) {
            return Q_NO_ANSWER;
        } else {
            int u = uds_check(rx.buf, rx.len, req, payload, plen);
            if (u == UDS_OK) return Q_OK;
            if (u == UDS_NEGATIVE) return Q_NEGATIVE;
            if (u == UDS_PENDING) deadline = esp_timer_get_time() + PENDING_MS * 1000LL;
            isotp_rx_reset(&rx);                 /* pending, or an answer to something else: keep listening */
        }
    }
}
