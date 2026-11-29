/* CAN through the chip's TWAI controller and a transceiver (TJA1042 on the carrier board). */
#include "sdkconfig.h"
#if !CONFIG_LOGGER_CAN_MCP2515
#include <string.h>
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "esp_twai.h"
#include "esp_twai_onchip.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "board.h"
#include "can_drv.h"

static const char *TAG = "can";
static twai_node_handle_t node;
static QueueHandle_t rxq;
static volatile uint32_t rx_total;
/* a frame handed to the driver must stay valid until it is on the bus */
static uint8_t tx_buf[8];
static twai_frame_t tx_frame;

static bool on_rx(twai_node_handle_t h, const twai_rx_done_event_data_t *e, void *ctx)
{
    (void)e; (void)ctx;
    rx_total++;
    uint8_t buf[8];
    twai_frame_t f = { .buffer = buf, .buffer_len = sizeof buf };
    BaseType_t woken = pdFALSE;
    if (twai_node_receive_from_isr(h, &f) == ESP_OK) {
        can_frame_t c = { .us = esp_timer_get_time(), .id = f.header.id, .ext = f.header.ide, .len = f.header.dlc > 8 ? 8 : (uint8_t)f.header.dlc };
        memcpy(c.d, buf, c.len);
        xQueueSendFromISR(rxq, &c, &woken);
    }
    return woken == pdTRUE;
}

bool candrv_start(QueueHandle_t q)
{
    rxq = q;
    gpio_set_level(PIN_CAN_STB, 0);
    twai_onchip_node_config_t cfg = {
        .io_cfg.tx = PIN_CAN_TX,
        .io_cfg.rx = PIN_CAN_RX,
        .io_cfg.quanta_clk_out = -1,
        .io_cfg.bus_off_indicator = -1,
        .bit_timing.bitrate = CAN_BITRATE,
        .fail_retry_cnt = 2,          /* a sleeping car does not acknowledge: give up instead of flooding the bus */
        .tx_queue_depth = 4,
        .flags.enable_listen_only = candrv_listen_only,
    };
    if (twai_new_node_onchip(&cfg, &node) != ESP_OK) { node = NULL; gpio_set_level(PIN_CAN_STB, 1); return false; }
    twai_event_callbacks_t cbs = { .on_rx_done = on_rx };
    twai_node_register_event_callbacks(node, &cbs, NULL);
    /* everything may come in: the answers sit on 11-bit and on 29-bit identifiers */
    twai_mask_filter_config_t std = { .id = 0, .mask = 0, .is_ext = false };
    twai_mask_filter_config_t ext = { .id = 0, .mask = 0, .is_ext = true };
    twai_node_config_mask_filter(node, 0, &std);
    twai_node_config_mask_filter(node, 1, &ext);
    if (twai_node_enable(node) != ESP_OK) { twai_node_delete(node); node = NULL; gpio_set_level(PIN_CAN_STB, 1); return false; }
    return true;
}

void candrv_stop(void)
{
    if (node) {
        twai_node_disable(node);
        twai_node_delete(node);
        node = NULL;
    }
    gpio_set_level(PIN_CAN_STB, 1);
}

/* A powered transceiver holds RXD high while the bus is idle and beats the pull-down. Without one,
 * or with the carrier board on USB only (transceiver unpowered), the pin reads low. */
bool candrv_present(void)
{
    if (node) return true;
    gpio_reset_pin(PIN_CAN_RX);
    gpio_set_direction(PIN_CAN_RX, GPIO_MODE_INPUT);
    gpio_set_pull_mode(PIN_CAN_RX, GPIO_PULLDOWN_ONLY);
    int high = 0;
    for (int i = 0; i < 20; i++) { esp_rom_delay_us(50); high += gpio_get_level(PIN_CAN_RX); }
    gpio_set_pull_mode(PIN_CAN_RX, GPIO_FLOATING);
    return high > 10;
}

void candrv_diag(can_diag_t *d)
{
    memset(d, 0, sizeof *d);
    d->rx_total = rx_total;
    twai_node_status_t st;
    twai_node_record_t rec;
    if (node && twai_node_get_info(node, &st, &rec) == ESP_OK) {
        d->up = true; d->tec = st.tx_error_count; d->rec = st.rx_error_count; d->state = st.state; d->bus_err = rec.bus_err_num;
    }
}

bool candrv_send(uint32_t id, bool ext, const uint8_t data[8])
{
    twai_node_status_t st;
    if (twai_node_get_info(node, &st, NULL) == ESP_OK && st.state == TWAI_ERROR_BUS_OFF) {
        ESP_LOGW(TAG, "bus off - recovering");
        twai_node_recover(node);
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    twai_node_transmit_wait_all_done(node, 20);
    memcpy(tx_buf, data, 8);
    memset(&tx_frame, 0, sizeof tx_frame);
    tx_frame.header.id = id;
    tx_frame.header.ide = ext;
    tx_frame.buffer = tx_buf;
    tx_frame.buffer_len = 8;
    if (twai_node_transmit(node, &tx_frame, 20) != ESP_OK) return false;
    return twai_node_transmit_wait_all_done(node, 60) == ESP_OK;
}
#endif
