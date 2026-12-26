/* What the main loop, the network task and ble_tx.c need of ESP-IDF, for the tests on a PC. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#define CONFIG_LOGGER_V2X 1
#define RTC_DATA_ATTR
#define RTC_NOINIT_ATTR
#define ESP_LOGE(t, ...) ((void)(t), sim_log(__VA_ARGS__))
#define ESP_LOGW(t, ...) ((void)(t), sim_log(__VA_ARGS__))
#define ESP_LOGI(t, ...) ((void)(t), sim_log(__VA_ARGS__))
void sim_log(const char *fmt, ...) __attribute__((format(__printf__, 1, 2)));
typedef int esp_err_t;
enum { ESP_OK, ESP_ERR_NVS_NO_FREE_PAGES, ESP_ERR_NVS_NEW_VERSION_FOUND, ESP_ERR_NVS_NOT_FOUND };
typedef enum { ESP_RST_POWERON, ESP_RST_SW, ESP_RST_DEEPSLEEP, ESP_RST_PANIC, ESP_RST_CPU_LOCKUP, ESP_RST_BROWNOUT, ESP_RST_PWR_GLITCH,
               ESP_RST_INT_WDT, ESP_RST_TASK_WDT, ESP_RST_WDT } esp_reset_reason_t;
esp_reset_reason_t esp_reset_reason(void);
void esp_restart(void) __attribute__((noreturn));
#define pdTRUE 1
#define pdMS_TO_TICKS(ms) (ms)
void vTaskDelay(int64_t ms);
int ulTaskNotifyTake(int clear, int64_t ms);
typedef int nvs_handle_t;
enum { NVS_READWRITE, NVS_READONLY };
esp_err_t nvs_flash_init(void);
esp_err_t nvs_flash_erase(void);
esp_err_t nvs_open(const char *ns, int mode, nvs_handle_t *h);
void nvs_close(nvs_handle_t h);
esp_err_t nvs_commit(nvs_handle_t h);
esp_err_t nvs_get_u32(nvs_handle_t h, const char *k, uint32_t *v);
esp_err_t nvs_set_u32(nvs_handle_t h, const char *k, uint32_t v);
esp_err_t nvs_get_str(nvs_handle_t h, const char *k, char *v, size_t *n);
esp_err_t nvs_set_str(nvs_handle_t h, const char *k, const char *v);
esp_err_t nvs_erase_key(nvs_handle_t h, const char *k);
