idf_component_register(
    SRCS "app_main.c" "can_bus.c" "can_twai.c" "can_mcp2515.c" "storage.c" "net.c" "power.c" "led.c" "webtest.c" "sniff.c" "sniff_ble.c" "ble.c" "ota.c" "v2x_radio.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES core esp_driver_twai esp_driver_gpio esp_driver_spi esp_driver_sdspi sdmmc fatfs vfs
                  esp_adc esp_coex esp_wifi esp_netif esp_event nvs_flash esp_http_client esp_http_server mbedtls esp_timer esp_system bt esp_app_format app_update esp_partition)

if(CONFIG_LOGGER_CAN_SNIFF)
    target_add_binary_data(${COMPONENT_LIB} "sniff.html" TEXT)
endif()
