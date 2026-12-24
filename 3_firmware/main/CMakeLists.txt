idf_component_register(
    SRCS "app_main.c" "obd_round.c" "trips.c" "can_bus.c" "can_twai.c" "can_mcp2515.c"
         "storage.c" "sd_card.c" "cfg_store.c" "sdlog.c" "flashbuf.c" "net.c" "wifi.c" "influx.c" "jolt_report.c"
         "ble_gatt.c" "ble_tx.c" "ble_cmd.c" "ble_v2x.c" "v2x_radio.c" "v2x_window.c" "v2x_capture.c"
         "power.c" "led.c" "webtest.c" "sniff.c" "sniff_ble.c" "ota.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES core esp_driver_twai esp_driver_gpio esp_driver_spi esp_driver_sdspi sdmmc fatfs vfs
                  esp_adc esp_coex esp_wifi esp_netif esp_event nvs_flash esp_http_client esp_http_server mbedtls esp_timer esp_system bt esp_app_format app_update esp_partition)

if(CONFIG_LOGGER_CAN_SNIFF)
    target_add_binary_data(${COMPONENT_LIB} "sniff.html" TEXT)
endif()
