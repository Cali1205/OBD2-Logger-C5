#include <sys/time.h>
#include "driver/gpio.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_sleep.h"
#include "board.h"
#include "logger.h"

static const char *TAG = "power";
static adc_oneshot_unit_handle_t adc;
static adc_cali_handle_t cali;

void power_init(void)
{
    /* Safe states first: transceiver asleep, card off. Both lines have pull-ups on the board,
     * so this is also what they do while the chip sleeps. */
    gpio_config_t out = { .pin_bit_mask = (1ULL << PIN_CAN_STB) | (1ULL << PIN_SD_EN), .mode = GPIO_MODE_OUTPUT };
    gpio_set_level(PIN_CAN_STB, 1);
    gpio_set_level(PIN_SD_EN, 1);
    gpio_config(&out);
    gpio_set_level(PIN_CAN_STB, 1);
    gpio_set_level(PIN_SD_EN, 1);

    adc_oneshot_unit_init_cfg_t unit = { .unit_id = ADC_UNIT_1 };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&unit, &adc));
    adc_oneshot_chan_cfg_t ch = { .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc, ADC_CHANNEL_0, &ch));       /* GPIO1 */
    adc_cali_curve_fitting_config_t cc = { .unit_id = ADC_UNIT_1, .chan = ADC_CHANNEL_0,
                                           .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT };
    if (adc_cali_create_scheme_curve_fitting(&cc, &cali) != ESP_OK) {
        cali = NULL;
        ESP_LOGW(TAG, "no ADC calibration - voltage is approximate");
    }
}

/* Without a divider (a bare Zero on the bench) GP1 floats and reads anything. A divider holds the
 * pin against the internal pull-down; a floating pin drops to zero at once. */
static bool pin_floats(void)
{
    int raw = 4095;
    gpio_pulldown_en(PIN_VBAT_ADC);
    esp_rom_delay_us(20);
    adc_oneshot_read(adc, ADC_CHANNEL_0, &raw);
    gpio_pulldown_dis(PIN_VBAT_ADC);
    return raw < 60;                             /* about 50 mV at the pin, 0.4 V at OBD pin 16 */
}

double vbat_read(void)
{
    int sum = 0, n = 0;
    for (int i = 0; i < 16; i++) {
        int raw, mv;
        if (adc_oneshot_read(adc, ADC_CHANNEL_0, &raw) != ESP_OK) continue;
        if (cali && adc_cali_raw_to_voltage(cali, raw, &mv) == ESP_OK) sum += mv;
        else sum += raw * 3300 / 4095;
        n++;
    }
    if (!n || pin_floats()) return 0.0;
    return (double)sum / n / 1000.0 * VBAT_DIVIDER;
}

int64_t dev_ms(void)
{
    /* The system clock is never set (no SNTP): it counts from power-on and keeps counting in deep
     * sleep. UTC is attached at upload time, see timefix_map(). */
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

void deep_sleep_s(int seconds)
{
    gpio_set_level(PIN_CAN_STB, 1);
    gpio_set_level(PIN_SD_EN, 1);
    esp_sleep_enable_timer_wakeup((uint64_t)seconds * 1000000ULL);
    esp_deep_sleep_start();
    for (;;) { }
}
