/* ISO-TP (ISO 15765-2) receive side and UDS answers. */
#include "core.h"
#include <string.h>

/* ================================================================ ISO-TP */
void isotp_rx_reset(isotp_rx_t *rx) { rx->len = rx->expected = 0; rx->next_sn = 0; rx->active = false; }

int isotp_rx_feed(isotp_rx_t *rx, const uint8_t *d, uint8_t n)
{
    if (n < 2) return ISOTP_MORE;
    uint8_t type = d[0] >> 4;
    if (type == 0) {                                   /* single frame */
        uint8_t l = d[0] & 0x0F;
        if (l == 0 || l > 7 || l > n - 1) return ISOTP_ERR;
        memcpy(rx->buf, d + 1, l); rx->len = rx->expected = l; rx->active = false;
        return ISOTP_DONE;
    }
    if (type == 1) {                                   /* first frame */
        uint16_t l = ((d[0] & 0x0F) << 8) | d[1];
        if (l < 8 || l > ISOTP_MAX) return ISOTP_ERR;
        rx->expected = l; rx->len = 0; rx->next_sn = 1; rx->active = true;
        for (uint8_t i = 2; i < n && rx->len < l; i++) rx->buf[rx->len++] = d[i];
        return ISOTP_SEND_FC;
    }
    if (type == 2) {                                   /* consecutive frame */
        if (!rx->active) return ISOTP_MORE;            /* stray frame of an older answer */
        if ((d[0] & 0x0F) != rx->next_sn) { rx->active = false; return ISOTP_ERR; }
        rx->next_sn = (rx->next_sn + 1) & 0x0F;
        for (uint8_t i = 1; i < n && rx->len < rx->expected; i++) rx->buf[rx->len++] = d[i];
        if (rx->len >= rx->expected) { rx->active = false; return ISOTP_DONE; }
        return ISOTP_MORE;
    }
    return ISOTP_MORE;                                 /* flow control from the other side: not for us */
}

void isotp_build_single(uint8_t out[8], const uint8_t *p, uint8_t n, uint8_t pad)
{
    memset(out, pad, 8);
    if (n > 7) n = 7;
    out[0] = n; memcpy(out + 1, p, n);
}

void isotp_build_fc(uint8_t out[8], uint8_t pad)
{
    memset(out, pad, 8);
    out[0] = 0x30; out[1] = 0x00; out[2] = 0x00;
}

/* ================================================================ UDS */
int uds_check(const uint8_t *r, size_t n, const uint8_t req[3], const uint8_t **payload, size_t *plen)
{
    if (n >= 3 && r[0] == 0x7F && r[1] == req[0]) return r[2] == 0x78 ? UDS_PENDING : UDS_NEGATIVE;
    if (n < 3 || r[0] != (uint8_t)(req[0] + 0x40) || r[1] != req[1] ||
        (req[0] != 0x19 && r[2] != req[2])) return UDS_MISMATCH;     /* 19 xx: r[2] is the availability mask, not an echo */
    *payload = r + 3; *plen = n - 3;
    return UDS_OK;
}

bool uds_dtc(const uint8_t *pl, size_t n, size_t i, uint32_t *code, uint8_t *status)
{
    if (i >= n / 4) return false;
    pl += 4 * i;
    *code = (uint32_t)pl[0] << 16 | (uint32_t)pl[1] << 8 | pl[2];
    *status = pl[3];
    return true;
}
