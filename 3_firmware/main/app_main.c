/* OBD2 logger for the ESP32-C5-Zero carrier board.
 *
 * Asleep, the chip wakes every few seconds, measures the voltage at OBD pin 16 and goes back to
 * sleep - without touching the CAN bus, because every request wakes the car. Only when the DC/DC
 * converter lifts the voltage (car on, or charging) does it start asking. When neither a drive nor
 * a charge has been seen for a while it stops asking, lets the car fall asleep and lets the
 * voltage decide again.
 *
 * Readings go to the card as text lines with the device clock; trips and charges are summarised
 * when they end. Whenever a known WLAN is in range the files are uploaded to InfluxDB 3. */
#include <math.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "logger.h"

static const char *TAG = "main";
#define MAGIC 0x0BD2C501u
#define APP_HOLD_MAX_MS 600000      /* the app keeps a parked car's logger up at most this long */
#define V2X_STILL_MS 15000          /* standing this long: a WLAN window ... */
#define V2X_WINDOW_GAP_MS 120000    /* ... at most this often */

typedef struct {
    uint32_t magic, epoch;
    bool pending;                 /* closed files are waiting on the card */
    int64_t last_try_ms;          /* last upload attempt while parked */
    float v_awake;
    int sleep_check_s, pending_retry_s;
} rtc_state_t;
static RTC_DATA_ATTR rtc_state_t rtc;

static cfg_t cfg;
static int app_window_s;          /* after plugging in: stay awake this long for the app, even with the car off */

static uint32_t next_epoch(void)
{
    nvs_handle_t h; uint32_t e = 0;
    if (nvs_open("logger", NVS_READWRITE, &h) != ESP_OK) return 0;
    nvs_get_u32(h, "epoch", &e);
    e = (e + 1) & 0xFFF;
    nvs_set_u32(h, "epoch", e);
    nvs_commit(h);
    nvs_close(h);
    return e;
}

static void go_to_sleep(sess_t *s) __attribute__((noreturn));

/* The app asked for a restart (new settings, new firmware): close a running trip or charge first. */
static void restart_if_asked(sess_t *s)
{
    if (!ble_reboot_pending()) return;
    ble_dtc_drop();
    close_sessions(s, rtc.epoch);
    storage_rotate();
    ESP_LOGI(TAG, "restart asked for by the app");
    vTaskDelay(pdMS_TO_TICKS(300));              /* the "ok reboot" still has to leave */
    esp_restart();
}

/* A wait the app can cut short (ble_cmd.c wakes the main task when it wants the sniffer). */
static void nap(int64_t ms) { if (ms > 0) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(ms)); }

/* The app is connected, or the logger was just plugged in: stay up for it, at most ten minutes.
 * True when the car came back on meanwhile: then reading it again matters more than the app. */
static bool hold_for_app(void)
{
    if (!cfg.ble) return false;
    int64_t t0 = dev_ms();
    bool low = false;
    while (ble_connected() || dev_ms() - t0 < (int64_t)app_window_s * 1000) {
        if (dev_ms() - t0 > APP_HOLD_MAX_MS) break;
        if (vbat_read() < cfg.v_awake) low = true;
        else if (low) { app_window_s = 0; return true; }
        led_rgb(0, 4, 4); vTaskDelay(pdMS_TO_TICKS(100)); led_rgb(0, 0, 0);
        nap(1900);
        restart_if_asked(NULL);
        if (ble_sniff_wanted()) sniff_ble(cfg.v_awake);
    }
    app_window_s = 0;
    return false;
}

static void go_to_sleep(sess_t *s)
{
    if (cfg.car2x) v2x_radio_stop();             /* the upload below needs the radio */
    led_rgb(0, 0, 8);
    can_stop();
    close_sessions(s, rtc.epoch);
    ble_state(app_window_s ? "setup" : "sleep", vbat_read());
    ble_dtc_drop();
    bool back = hold_for_app();
    storage_rotate();
    if (!back) net_flush(45);                    /* arrived at home: the files go out before the car is locked */
    restart_if_asked(NULL);
    rtc.pending = storage_pending() && storage_durable();
    if (storage_pending() && !storage_durable()) ESP_LOGW(TAG, "no card: what has not been uploaded is lost with the sleep");
    rtc.last_try_ms = dev_ms();
    net_stop();
    ble_stop();
    storage_unmount();
    led_rgb(0, 0, 0);
    ESP_LOGI(TAG, "sleeping (%s)", rtc.pending ? "data waiting for upload" : "everything uploaded");
    deep_sleep_s(back ? 1 : rtc.sleep_check_s);  /* car back on: wake at once, the usual start reads it again */
}

/* usb: powered from USB with a working transceiver (test set-up, or the bench). There is no voltage
 * to go by, so it never sleeps; it returns once the bus stays silent, true if a car answered. */
static bool active_usb_exit(sess_t *sess, bool heard)
{
    can_stop();
    if (cfg.car2x) v2x_radio_stop();
    close_sessions(sess, rtc.epoch);
    ble_state("bench", vbat_read());             /* no new request from here on ... */
    ble_dtc_drop();                              /* ... and none left waiting */
    return heard;
}

/* a round with a charge level: time reference, jolt, trip and charge bookkeeping */
static void handle_sample(sess_t *sess, const sample_t *x)
{
    car_clock(&cfg, rtc.epoch);
    net_report(x, sess->charge.active);
    sessions_feed(sess, x);
    ble_session(sess->trip.active ? sess->trip.start_ms : -1, sess->charge.active ? sess->charge.start_ms : -1);
    keep_open(sess, rtc.epoch);
}

typedef struct { int64_t still_since, last_window; bool open; } car2x_t;

/* every round with Car2X: opens a WLAN window when due, closes it when its attempt is over */
static void car2x_tick(car2x_t *w, const sample_t *x)
{
    if (x->has_soc) {
        /* the own car is the sender where OBD puts the car; standing 15 s: a WLAN window, at most every two
         * minutes. Only Car2X pauses for it: the rounds go on. */
        v2x_car(x->has_gps ? x->lat : NAN, x->has_gps ? x->lon : NAN, x->has_speed ? x->speed : NAN);
        bool still = x->has_speed && x->speed < 1;
        if (!still) w->still_since = -1;
        else if (w->still_since < 0) w->still_since = dev_ms();
        /* below upload_fill_pct the drive goes up at home; from upload_force_pct on also while moving */
        int fill = storage_fill_pct();
        bool stop = still && dev_ms() - w->still_since >= V2X_STILL_MS && fill >= cfg.upload_fill_pct;
        bool force = cfg.upload_force_pct && fill >= cfg.upload_force_pct;
        if (!w->open && (stop || force) && dev_ms() - w->last_window >= V2X_WINDOW_GAP_MS) v2x_window_begin(true);
    }
    /* an open WLAN window closes when its attempt is over; the two minutes count from then */
    if ((w->open = v2x_window_poll())) w->last_window = dev_ms();
}

/* The app's request for fault codes; returns how long it took. */
static int64_t scan_if_asked(void)
{
    if (!ble_dtc_take()) return 0;
    int64_t t = dev_ms();
    read_faults(&cfg);
    return dev_ms() - t;
}

/* The quiet time: a request for fault codes is served and the quiet goes on; anything else the app wants ends it. */
static void quiet_wait(void)
{
    int64_t until = dev_ms() + cfg.quiet_len_s * 1000LL;
    while (dev_ms() < until) {
        if (ble_dtc_take()) {
            if (can_start()) { read_faults(&cfg); can_stop(); }
            else ble_say("err dtc car not reachable");
        }
        nap(until - dev_ms());
        if (ble_sniff_wanted() || ble_reboot_pending()) return;
    }
}

/* Stop asking for a while. False: on USB and CAN did not come back. */
static bool quiet_phase(sess_t *sess, bool usb, int silent)
{
    /* Stop asking. If the car was only awake because of us it now falls asleep and the
     * voltage drops; if it is awake on its own the voltage stays up and we carry on. */
    can_stop();
    if (silent < 3 || usb || vbat_read() >= cfg.v_awake) {
        ESP_LOGI(TAG, "nothing happening - leaving the bus alone for %d s", cfg.quiet_len_s);
        ble_state("quiet", vbat_read());
        quiet_wait();
    }
    double v = vbat_read();
    if (!usb && v < cfg.v_awake) { ESP_LOGI(TAG, "%.2f V - the car is off", v); go_to_sleep(sess); }
    if (!can_start()) { if (usb) return false; go_to_sleep(sess); }
    return true;
}

static bool active(bool usb)
{
    static uint8_t fail[160]; static bool dropped[160];
    _Static_assert(sizeof fail == sizeof dropped, "same length");
    memset(fail, 0, sizeof fail); memset(dropped, 0, sizeof dropped);
    if (profile_meb.nqueries > sizeof fail) { ESP_LOGE(TAG, "profile has too many queries"); if (usb) return false; go_to_sleep(NULL); }
    static sess_t sess;
    sess_init(&sess, cfg.trip_gap_s);
    if (!can_start()) { ESP_LOGE(TAG, "CAN did not start"); if (usb) return false; go_to_sleep(NULL); }
    /* On 12 V start Car2X at once; on USB wait until a car actually answers so probing does not toggle the radio */
    if (cfg.car2x && !usb) v2x_radio_start();
    car2x_t car2x = { .still_since = -1, .last_window = v2x_on(&cfg) ? dev_ms() : 0 };
    int64_t last_busy = dev_ms();
    int silent = 0;
    bool heard = false;
    for (uint32_t round = 0;; round++) {
        int64_t t0 = dev_ms();
        sample_t x;
        restart_if_asked(&sess);
        last_busy += scan_if_asked();             /* a scan is not idle time */
        if (ble_sniff_wanted()) {
            /* two testers asking at once confuse the control units: the logger steps back while the other one works */
            can_stop();
            ble_dtc_drop();                       /* asked for in the same breath as the sniffer */
            sniff_ble(cfg.v_awake);
            if (!can_start()) { if (usb) return active_usb_exit(&sess, heard); go_to_sleep(&sess); }
            last_busy = dev_ms(); silent = 0;
        }
        if (!usb) ble_state("active", vbat_read());
        led_rgb(0, 6, 0);
        int answered = read_round(&cfg, round, fail, dropped, &x);
        led_rgb(0, 0, 0);
        if (usb && answered) {
            ble_state("usb", vbat_read());
            if (cfg.car2x && !heard) v2x_radio_start();
        }
        heard = heard || answered;
        /* on USB a bus that never answered is not worth three rounds: back to waiting */
        if (usb && !answered && (!heard || silent >= 2)) {
            ESP_LOGI(TAG, "USB: transceiver powered, %s", heard ? "the car stopped answering" : "no car answering");
            return active_usb_exit(&sess, heard);
        }
        if (x.has_soc) handle_sample(&sess, &x);
        if (v2x_on(&cfg)) car2x_tick(&car2x, &x);
        silent = answered ? 0 : silent + 1;
        if (sess_busy(&sess, dev_ms())) last_busy = dev_ms();

        bool idle = dev_ms() - last_busy > (int64_t)cfg.quiet_after_s * 1000;
        if (silent >= 3 || idle) {
            if (!quiet_phase(&sess, usb, silent)) return active_usb_exit(&sess, heard);
            last_busy = dev_ms(); silent = 0;
            continue;
        }
        int64_t wait = (int64_t)cfg.interval_s * 1000 - (dev_ms() - t0);
        nap(wait);
    }
}

/* No 12 V at OBD pin 16: on USB. The carrier board's transceiver then has no supply and there is
 * nothing to read; card, settings and upload can still be tried. A test set-up of only the Zero and
 * a transceiver breakout has a powered transceiver: then the bus is asked as in the car, without sleep. */
/* On USB: is a car on the bus? Then it is read as in the car until it stops answering, and the trip
 * goes up at once: on the car's USB socket the power may be gone soon after. */
static bool car_check(void)
{
    if (!can_present() || !active(true)) return false;
    net_flush(40);
    return true;
}

static void bench(void)
{
    ESP_LOGW(TAG, "no supply at OBD pin 16 - on USB, never sleeping");
#ifdef CONFIG_LOGGER_V2X_CAPTURE
    if (cfg.car2x) v2x_bench(car_check);       /* debug capture build: asks the bus before every cycle */
#endif
    for (int i = 0;; i++) {
        bool car = i % 6 == 0 && car_check();      /* every 30 s */
        led_rgb(6, 3, 0);
        if (!car && i % 12 == 0) net_flush(40);
        led_rgb(0, 0, 0);
        ESP_LOGI(TAG, "pin 16: %.2f V, files waiting: %s", vbat_read(), storage_pending() ? "yes" : "no");
        ble_state("bench", vbat_read());
        restart_if_asked(NULL);
        if (ble_sniff_wanted()) sniff_ble(cfg.v_awake);
        nap(5000);
        if (vbat_read() > VBAT_NO_SUPPLY) esp_restart();
    }
}

void app_main(void)
{
    power_init();
#ifdef CONFIG_LOGGER_CAN_TEST
    nvs_flash_init();
    led_init();
    cfg_defaults(&cfg);
    can_test(&cfg);
#endif
#ifdef CONFIG_LOGGER_CAN_SNIFF
    nvs_flash_init();
    led_init();
    sniff_main();
#endif
    bool cold = esp_reset_reason() != ESP_RST_DEEPSLEEP || rtc.magic != MAGIC;
    double v = vbat_read();
    bool parked_upload = false;
    if (!cold && v < rtc.v_awake) {
        parked_upload = rtc.pending && dev_ms() - rtc.last_try_ms >= (int64_t)rtc.pending_retry_s * 1000;
        if (!parked_upload) deep_sleep_s(rtc.sleep_check_s);     /* the usual case: a few milliseconds awake */
    }

    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    led_init();
    cfg_defaults(&cfg);
    if (cold) {
        memset(&rtc, 0, sizeof rtc);
        rtc.magic = MAGIC;
        rtc.epoch = next_epoch();
        rtc.v_awake = (float)cfg.v_awake; rtc.sleep_check_s = cfg.sleep_check_s; rtc.pending_retry_s = cfg.pending_retry_s;
        ESP_LOGI(TAG, "power-on, epoch %03X", (unsigned)rtc.epoch);
    }
    if (!storage_mount()) {
        /* Without a card the rounds wait packed in the flash buffer (or, with an old partition table, a few
         * minutes in RAM) for an upload. The settings then come from NVS, where the app saves them. Red three times. */
        for (int i = 0; i < 3; i++) { led_rgb(12, 0, 0); vTaskDelay(pdMS_TO_TICKS(150)); led_rgb(0, 0, 0); vTaskDelay(pdMS_TO_TICKS(350)); }
        ESP_LOGE(TAG, "no microSD card - rounds wait in the flash buffer, settings from NVS");
    }
    if (!storage_load_config(&cfg)) ESP_LOGW(TAG, "no settings yet - defaults, no upload");
    rtc.v_awake = (float)cfg.v_awake; rtc.sleep_check_s = cfg.sleep_check_s; rtc.pending_retry_s = cfg.pending_retry_s;
    close_left_open();
    storage_set_epoch(rtc.epoch);
    net_start(&cfg, rtc.epoch);
    if (cfg.ble) {
        /* a new phone can pair on the bench, or within five minutes of plugging the logger in */
        ble_start(&cfg, v < VBAT_NO_SUPPLY ? -1 : cold ? 300 : 0, rtc.epoch);
        ble_state("boot", v);
        if (cold) app_window_s = 120;
    }
    ota_confirm();          /* storage, network and Bluetooth are up: an image that crashes before this rolls back.
                             * Until the next start the flash buffer therefore leaves the old image's slot alone. */
    ESP_LOGI(TAG, "pin 16: %.2f V, vehicle %s, %u queries%s", v, cfg.vehicle, (unsigned)profile_meb.nqueries, cfg.car2x ? ", Car2X on" : "");

    if (v < VBAT_NO_SUPPLY) bench();
    if (parked_upload || v < cfg.v_awake) go_to_sleep(NULL);      /* parked: one upload attempt, then back to sleep */
    active(false);
}
