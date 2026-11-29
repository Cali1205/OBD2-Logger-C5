/* CAN through an MCP2515 module (the common blue board with a TJA1050) for the breadboard set-up.
 * The module shares MOSI/MISO/SCK with the card; see ../../4_breadboard_prototype/README.md for the wiring. */
#include "sdkconfig.h"
#if CONFIG_LOGGER_CAN_MCP2515
#include <string.h>
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "board.h"
#include "can_drv.h"

static const char *TAG = "mcp2515";

enum { CMD_RESET = 0xC0, CMD_READ = 0x03, CMD_WRITE = 0x02, CMD_MODIFY = 0x05, CMD_STATUS = 0xA0,
       CMD_READ_RX0 = 0x90, CMD_READ_RX1 = 0x94, CMD_LOAD_TX0 = 0x40, CMD_RTS_TX0 = 0x81 };
enum { CANSTAT = 0x0E, CANCTRL = 0x0F, CNF3 = 0x28, CNF2 = 0x29, CNF1 = 0x2A, CANINTE = 0x2B, CANINTF = 0x2C,
       EFLG = 0x2D, TXB0CTRL = 0x30, RXB0CTRL = 0x60, RXB1CTRL = 0x70 };
#define TXREQ 0x08

/* 500 kbit/s: 8 quanta per bit at 8 MHz, 16 at 16 MHz; sample point 62.5 % / 56 % (the values everybody uses) */
#if CONFIG_LOGGER_MCP2515_OSC_MHZ == 16
static const uint8_t cnf[3] = { 0x00, 0xF0, 0x86 };
#else
static const uint8_t cnf[3] = { 0x00, 0x90, 0x82 };
#endif

static spi_device_handle_t dev;
static SemaphoreHandle_t lock;
static TaskHandle_t task;
static QueueHandle_t rxq;
static volatile bool running;
static bool own_bus;

static bool xfer(const uint8_t *tx, uint8_t *rx, size_t n)
{
    spi_transaction_t t = { .length = n * 8, .tx_buffer = tx, .rx_buffer = rx };
    return spi_device_transmit(dev, &t) == ESP_OK;
}
static uint8_t rd(uint8_t reg) { uint8_t tx[3] = { CMD_READ, reg, 0 }, rx[3] = { 0 }; xfer(tx, rx, 3); return rx[2]; }
static void wr(uint8_t reg, uint8_t v) { uint8_t tx[3] = { CMD_WRITE, reg, v }; xfer(tx, NULL, 3); }
static void modify(uint8_t reg, uint8_t mask, uint8_t v) { uint8_t tx[4] = { CMD_MODIFY, reg, mask, v }; xfer(tx, NULL, 4); }

static void read_rx(uint8_t cmd)                    /* reading the buffer this way also clears its interrupt flag */
{
    uint8_t tx[14] = { cmd }, rx[14] = { 0 };
    if (!xfer(tx, rx, 14)) return;
    const uint8_t *b = rx + 1;                       /* SIDH SIDL EID8 EID0 DLC D0..D7 */
    can_frame_t f = { .us = esp_timer_get_time(), .ext = b[1] & 0x08, .len = (b[4] & 0x0F) > 8 ? 8 : (b[4] & 0x0F) };
    f.id = ((uint32_t)b[0] << 3) | (b[1] >> 5);
    if (f.ext) f.id = (f.id << 18) | ((uint32_t)(b[1] & 0x03) << 16) | ((uint32_t)b[2] << 8) | b[3];
    memcpy(f.d, b + 5, f.len);
    xQueueSend(rxq, &f, 0);
}

static void IRAM_ATTR on_int(void *arg)
{
    (void)arg;
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(task, &woken);
    if (woken) portYIELD_FROM_ISR();
}

static void rx_task(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5));          /* the timeout covers a missed edge */
        while (running && gpio_get_level(PIN_MCP_INT) == 0) {
            xSemaphoreTake(lock, portMAX_DELAY);
            if (running) {
                uint8_t tx[2] = { CMD_STATUS, 0 }, st[2] = { 0 };
                xfer(tx, st, 2);
                if (st[1] & 0x01) read_rx(CMD_READ_RX0);
                if (st[1] & 0x02) read_rx(CMD_READ_RX1);
                if (!(st[1] & 0x03)) wr(CANINTF, 0);          /* anything else that pulled the line */
                if (rd(EFLG) & 0xC0) modify(EFLG, 0xC0, 0);   /* receive overflow: carry on */
            }
            xSemaphoreGive(lock);
        }
    }
}

bool candrv_start(QueueHandle_t q)
{
    rxq = q;
    if (!lock) lock = xSemaphoreCreateMutex();
    /* normally the card has set the bus up already */
    spi_bus_config_t bus = { .mosi_io_num = PIN_SD_MOSI, .miso_io_num = PIN_SD_MISO, .sclk_io_num = PIN_SD_CLK,
                             .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = 4000 };
    own_bus = spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) == ESP_OK;
    spi_device_interface_config_t dc = { .mode = 0, .clock_speed_hz = 2 * 1000 * 1000, .spics_io_num = PIN_MCP_CS, .queue_size = 2 };
    if (spi_bus_add_device(SPI2_HOST, &dc, &dev) != ESP_OK) { dev = NULL; goto fail; }

    uint8_t reset = CMD_RESET;
    xfer(&reset, NULL, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
    if ((rd(CANSTAT) & 0xE0) != 0x80) { ESP_LOGE(TAG, "no MCP2515 answering - wiring, supply?"); goto fail; }
    wr(CNF1, cnf[0]); wr(CNF2, cnf[1]); wr(CNF3, cnf[2]);
    wr(RXB0CTRL, 0x64);                 /* take everything (11- and 29-bit), overflow into buffer 1 */
    wr(RXB1CTRL, 0x60);
    wr(CANINTF, 0);
    wr(CANINTE, 0x03);                  /* interrupt on a frame in either buffer */
    const uint8_t mode = candrv_listen_only ? 0x60 : 0x00;   /* listen-only or normal */
    wr(CANCTRL, mode);                  /* clock output off */
    vTaskDelay(pdMS_TO_TICKS(2));
    if ((rd(CANSTAT) & 0xE0) != mode) { ESP_LOGE(TAG, "MCP2515 does not enter mode %02X", mode); goto fail; }

    gpio_config_t in = { .pin_bit_mask = 1ULL << PIN_MCP_INT, .mode = GPIO_MODE_INPUT, .pull_up_en = 1, .intr_type = GPIO_INTR_NEGEDGE };
    gpio_config(&in);
    if (!task) {
        xTaskCreate(rx_task, "mcp2515", 3072, NULL, 10, &task);
        gpio_install_isr_service(0);
    }
    gpio_isr_handler_add(PIN_MCP_INT, on_int, NULL);
    running = true;
    return true;
fail:
    if (dev) { spi_bus_remove_device(dev); dev = NULL; }
    if (own_bus) { spi_bus_free(SPI2_HOST); own_bus = false; }
    return false;
}

bool candrv_present(void) { return true; }     /* the module brings its own supply; can_start finds out whether it answers */

void candrv_stop(void)
{
    if (!dev) return;
    gpio_isr_handler_remove(PIN_MCP_INT);
    xSemaphoreTake(lock, portMAX_DELAY);
    running = false;
    modify(TXB0CTRL, TXREQ, 0);
    wr(CANINTE, 0);
    wr(CANCTRL, 0x20);                  /* sleep; the TJA1050 on the module has no standby and stays on */
    spi_bus_remove_device(dev); dev = NULL;
    if (own_bus) { spi_bus_free(SPI2_HOST); own_bus = false; }
    xSemaphoreGive(lock);
}

static bool tx_idle(int ms)
{
    for (int i = 0; i <= ms; i++) {
        if (!(rd(TXB0CTRL) & TXREQ)) return true;
        xSemaphoreGive(lock); vTaskDelay(pdMS_TO_TICKS(1)); xSemaphoreTake(lock, portMAX_DELAY);
        if (!running) return false;
    }
    return false;
}

void candrv_diag(can_diag_t *d) { memset(d, 0, sizeof *d); }

bool candrv_send(uint32_t id, bool ext, const uint8_t data[8])
{
    if (!running) return false;
    bool ok = false;
    xSemaphoreTake(lock, portMAX_DELAY);
    if (running && tx_idle(20)) {
        uint8_t tx[14] = { CMD_LOAD_TX0 };
        if (ext) {
            tx[1] = (uint8_t)(id >> 21); tx[2] = (uint8_t)(((id >> 13) & 0xE0) | 0x08 | ((id >> 16) & 0x03));
            tx[3] = (uint8_t)(id >> 8);  tx[4] = (uint8_t)id;
        } else {
            tx[1] = (uint8_t)(id >> 3);  tx[2] = (uint8_t)(id << 5);
        }
        tx[5] = 8;
        memcpy(tx + 6, data, 8);
        uint8_t rts = CMD_RTS_TX0;
        if (xfer(tx, NULL, 14) && xfer(&rts, NULL, 1)) ok = tx_idle(60);
    }
    /* a sleeping car does not acknowledge: give up instead of flooding the bus */
    if (!ok && running) modify(TXB0CTRL, TXREQ, 0);
    xSemaphoreGive(lock);
    return ok;
}
#endif
