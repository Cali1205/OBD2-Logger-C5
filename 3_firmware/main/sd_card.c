/* microSD: the switched supply and the FAT mount. */
#include <sys/stat.h>
#include "driver/gpio.h"
#include "driver/sdspi_host.h"
#include "driver/spi_common.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"
#include "board.h"
#include "storage_priv.h"

static const char *TAG = "sd";
static sdmmc_card_t *card;
SemaphoreHandle_t storage_mtx;

bool storage_mount(void)
{
    if (card) return true;
    if (!storage_mtx) storage_mtx = xSemaphoreCreateMutex();
    gpio_set_level(PIN_SD_EN, 0);                       /* R7/C10 ramp the gate: give the card time */
    vTaskDelay(pdMS_TO_TICKS(150));
    spi_bus_config_t bus = { .mosi_io_num = PIN_SD_MOSI, .miso_io_num = PIN_SD_MISO, .sclk_io_num = PIN_SD_CLK,
                             .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = 4000 };
    esp_err_t be = spi_bus_initialize(SPI2_HOST, &bus, SDSPI_DEFAULT_DMA);
    if (be != ESP_OK && be != ESP_ERR_INVALID_STATE) { gpio_set_level(PIN_SD_EN, 1); flashbuf_init(); return false; }   /* INVALID_STATE: already set up */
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
        flashbuf_init();
        return false;
    }
    mkdir(LOGDIR, 0775);
    return true;
}

void storage_unmount(void)
{
    if (!card) return;
    xSemaphoreTake(storage_mtx, portMAX_DELAY);
    sdlog_close();
    esp_vfs_fat_sdcard_unmount(MNT, card);
    card = NULL;
    spi_bus_free(SPI2_HOST);
    /* no pin may feed the unpowered card through its protection diodes */
    const int pins[] = { PIN_SD_MOSI, PIN_SD_MISO, PIN_SD_CLK, PIN_SD_CS };
    for (size_t i = 0; i < sizeof pins / sizeof pins[0]; i++) { gpio_reset_pin(pins[i]); gpio_set_pull_mode(pins[i], GPIO_FLOATING); }
    gpio_set_level(PIN_SD_EN, 1);
    xSemaphoreGive(storage_mtx);
}

bool storage_has_card(void) { return card != NULL; }
