#include "led_strip.h"
#include "board.h"
#include "logger.h"

static led_strip_handle_t strip;

void led_init(void)
{
    led_strip_config_t cfg = { .strip_gpio_num = PIN_LED, .max_leds = 1, .led_model = LED_MODEL_WS2812 };
    led_strip_rmt_config_t rmt = { .resolution_hz = 10 * 1000 * 1000 };
    if (led_strip_new_rmt_device(&cfg, &rmt, &strip) != ESP_OK) strip = NULL;
    led_rgb(0, 0, 0);
}

void led_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    if (!strip) return;
    if (r | g | b) { led_strip_set_pixel(strip, 0, r, g, b); led_strip_refresh(strip); }
    else led_strip_clear(strip);
}
