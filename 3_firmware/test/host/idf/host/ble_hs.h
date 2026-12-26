/* What ble_tx.c needs of NimBLE, for test_up.c. */
#pragma once
#include "idf.h"
#include "freertos/task.h"
#define BLE_HS_CONN_HANDLE_NONE 0xFFFF
enum { BLE_HS_ENOMEM = 6, BLE_HS_EBUSY = 15 };
typedef struct { uint8_t type, value[16]; } ble_uuid128_t;
struct ble_gap_event;
struct ble_gap_conn_desc { struct { bool encrypted, authenticated; } sec_state; };
struct os_mbuf;
int ble_gap_conn_find(uint16_t c, struct ble_gap_conn_desc *d);
uint16_t ble_att_mtu(uint16_t c);
struct os_mbuf *ble_hs_mbuf_from_flat(const void *p, uint16_t n);
int ble_gatts_notify_custom(uint16_t c, uint16_t handle, struct os_mbuf *om);
int os_msys_num_free(void);
