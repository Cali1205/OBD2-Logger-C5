/* OBD2 logger for the ESP32-C5-Zero carrier board.
 *
 * Asleep, the chip wakes every few seconds, measures the voltage at OBD pin 16 and goes back to
 * sleep - without touching the CAN bus, because every request wakes the car. Only when the DC/DC
 * converter lifts the voltage (car on, or charging) does it start asking. A locked car sounds the
 * alarm when it is asked, so the asking ends as soon as the car is switched off (use_feed), and only
 * something that needs no request starts it again: the voltage, a new power-on, or the car's own
 * Car2X messages from the road.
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
#define WAIT_ON_S 4                 /* the car is on already, or it is not and may be locked: two rounds to tell */
#define UPLOAD_IDLE_MS 45000        /* before the sleep: give up when nothing got through for this long ... */
#define UPLOAD_MAX_MS 600000        /* ... and after this in any case */

typedef struct {
    uint32_t magic, epoch;
    bool pending;                 /* closed files are waiting on the card */
    int64_t last_try_ms;          /* last upload attempt while parked */
    float v_awake;
    int sleep_check_s, pending_retry_s;
} rtc_state_t;
static RTC_DATA_ATTR rtc_state_t rtc;
/* The car's last position, NAN if not known, and whether it stands there switched off: a restart (the app, a crash)
 * does not start the asking again. Only a power-on and the wake-up from the sleep do. */
static RTC_NOINIT_ATTR struct { uint32_t magic; bool parked; double lat, lon; } car;

static cfg_t cfg;
static int64_t bench_ms;          /* on USB: since when ... */
static int wait_on_s;             /* ... and how long the car is asked whether it is switched on */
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

/* where the car was parked, for the next power-on: it may be driven off before it gives a position */
static void parking_place(bool save)
{
    nvs_handle_t h; double p[2] = { car.lat, car.lon }; size_t n = sizeof p;
    if (nvs_open("logger", NVS_READWRITE, &h) != ESP_OK) return;
    if (save) { nvs_set_blob(h, "place", p, n); nvs_commit(h); }
    else if (nvs_get_blob(h, "place", p, &n) == ESP_OK && n == sizeof p) { car.lat = p[0]; car.lon = p[1]; }
    nvs_close(h);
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

/* Arrived at home: the files go out before the sleep, for as long as the server takes them. True when the car
 * came back on meanwhile. */
static bool upload_parked(void)
{
    int64_t t0 = dev_ms(), last = t0;
    uint32_t n = net_batches();
    bool low = false;
    net_flush(0);
    while (!net_flush_done() && !ble_reboot_pending() && dev_ms() - last < UPLOAD_IDLE_MS && dev_ms() - t0 < UPLOAD_MAX_MS) {
        vTaskDelay(pdMS_TO_TICKS(200));
        if (net_batches() != n) { n = net_batches(); last = dev_ms(); }
        if (vbat_read() < cfg.v_awake) low = true;
        else if (low) return true;
    }
    return false;
}

static void go_to_sleep(sess_t *s)
{
    car.parked = false;                          /* from here on the voltage tells */
    if (cfg.car2x) v2x_radio_stop();             /* the upload below needs the radio */
    led_rgb(0, 0, 8);
    can_stop();
    close_sessions(s, rtc.epoch);
    ble_state(app_window_s ? "setup" : "sleep", vbat_read());
    ble_dtc_drop();
    bool back = hold_for_app();
    storage_rotate();
    back = back || upload_parked();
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

/* a round with a charge level: jolt, trip and charge bookkeeping */
static void handle_sample(sess_t *sess, const sample_t *x)
{
    net_report(x, sess->charge.active);
    sessions_feed(sess, x);
    ble_session(sess->trip.active ? sess->trip.start_ms : -1, sess->charge.active ? sess->charge.start_ms : -1);
    keep_open(sess, rtc.epoch, false);
    static int64_t fix_ms;
    if (x->has_gps) { car.lat = x->lat; car.lon = x->lon; fix_ms = x->dev_ms; }
    else if (x->has_speed && x->speed >= 1 && x->dev_ms - fix_ms > 30000) car.lat = car.lon = NAN;   /* driven on without one */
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

/* 12 V: twice below the threshold, a second apart. Needs no request, so it is looked at before every round. */
static bool voltage_gone(void)
{
    if (vbat_read() >= cfg.v_awake) return false;
    nap(1000);
    return vbat_read() < cfg.v_awake;
}

/* The car is off and may be locked: nothing goes onto the bus any more, whatever the app asks for. What waits is
 * uploaded. Returns when the car is driven off, which its own Car2X messages tell; without Car2X the end is the
 * sleep (12 V) or the next power-on (USB). The sniffer runs here too: while it listens, the car may be locked. */
static void parked(sess_t *sess, bool usb)
{
    can_stop();
    if (!car.parked) parking_place(true);
    car.parked = true;
    ESP_LOGI(TAG, "not asking the car any more");
    ble_state("quiet", vbat_read());             /* no new request for fault codes from here on ... */
    ble_dtc_drop();                              /* ... and none left waiting */
    keep_open(sess, rtc.epoch, true);            /* on a USB socket the power is gone any moment */
    storage_rotate();
    v2x_park(car.lat, car.lon);
    /* off for a moment only, at a gate or a shop: the trip goes on until trip_gap_s are over */
    int64_t end = sess->trip.active ? sess->trip.last_active_ms + sess->trip_gap_ms : 0, next_window = 0;
    bool open = true;
    if (!v2x_on(&cfg)) net_flush(0);             /* from then on the network task looks for a WLAN by itself */
    while (!v2x_driven_off()) {
        restart_if_asked(sess);
        if (ble_sniff_wanted()) sniff_ble(cfg.v_awake);
        double v = vbat_read();
        if (!usb && voltage_gone()) go_to_sleep(sess);
        if (usb && v > VBAT_NO_SUPPLY) { car.parked = false; close_sessions(sess, rtc.epoch); storage_rotate(); esp_restart(); }
        if (open && dev_ms() >= end) { close_sessions(sess, rtc.epoch); storage_rotate(); open = false; next_window = 0; }
        if (v2x_window_poll()) next_window = dev_ms() + V2X_WINDOW_GAP_MS;
        else if (v2x_on(&cfg) && dev_ms() >= next_window && storage_pending()) v2x_window_begin(false);
        nap(2000);
    }
    ESP_LOGI(TAG, "the car is being driven again");
    car.parked = false;
}

static bool active(bool usb)
{
    static sess_t sess;
    sess_init(&sess, cfg.trip_gap_s);
    if (!can_start(cfg.can_pad)) { ESP_LOGE(TAG, "CAN did not start"); if (usb) return false; go_to_sleep(NULL); }
    /* On 12 V start Car2X at once; on USB wait until a car actually answers so probing does not toggle the radio */
    if (cfg.car2x && (!usb || car.parked)) v2x_radio_start();
    car2x_t car2x = { .still_since = -1, .last_window = v2x_on(&cfg) ? dev_ms() : 0 };
    use_t use;
    use_init(&use, usb ? bench_ms : dev_ms(), usb ? wait_on_s : WAIT_ON_S, cfg.quiet_after_s);
    bool off = car.parked, heard = off, rolling = false;     /* off already: restarted while the car stands switched off */
    for (uint32_t round = 0;; round++) {
        if (off) {
            parked(&sess, usb);
            if (!can_start(cfg.can_pad)) { if (usb) return active_usb_exit(&sess, heard); go_to_sleep(&sess); }
            use_init(&use, dev_ms(), WAIT_ON_S, cfg.quiet_after_s);
            off = false;
        }
        int64_t t0 = dev_ms();
        sample_t x;
        restart_if_asked(&sess);
        if (!usb && !rolling && voltage_gone()) { ESP_LOGI(TAG, "%.2f V - the car is off", vbat_read()); go_to_sleep(&sess); }
        if (ble_sniff_wanted()) {
            /* two testers asking at once confuse the control units: the logger steps back while the other one works */
            if (rolling) car.lat = car.lon = NAN;    /* where it parks after that is not known */
            if (cfg.car2x && !heard) v2x_radio_start();
            off = heard = true;
            continue;
        }
        if (!usb) ble_state("active", vbat_read());
        led_rgb(0, 6, 0);
        int answered = read_round(&cfg, round, &x);
        led_rgb(0, 0, 0);
        if (usb && answered) {
            ble_state("usb", vbat_read());
            if (cfg.car2x && !heard) v2x_radio_start();
        }
        heard = heard || answered;
        /* on USB a bus that never answered: back to waiting */
        if (!heard && usb) {
            ESP_LOGI(TAG, "USB: transceiver powered, no car answering");
            return active_usb_exit(&sess, heard);
        }
        rolling = x.has_speed && x.speed >= 1;
        use_act_t act = use_feed(&use, &x);
        if (x.has_soc) handle_sample(&sess, &x);
        if (v2x_on(&cfg)) car2x_tick(&car2x, &x);
        if ((off = act == USE_STOP)) continue;
        if (act != USE_ASK || !use.seen) ble_dtc_drop();
        else {
            car_clock(rtc.epoch);
            if (ble_dtc_take()) read_faults();
        }
        nap(act == USE_AGAIN ? 1000 : (int64_t)cfg.interval_s * 1000 - (dev_ms() - t0));
    }
}

/* No 12 V at OBD pin 16: on USB. The carrier board's transceiver then has no supply and there is
 * nothing to read; card, settings and upload can still be tried. A test set-up of only the Zero and
 * a transceiver breakout has a powered transceiver: then the bus is asked as in the car, without sleep. */

/* Is a car on the bus? Then it is read as in the car. Only at the beginning: the car's USB socket has power because
 * the car was opened. Later it may be locked again. */
static bool may_ask(void) { return dev_ms() - bench_ms <= wait_on_s * 1000 && can_present(); }
static bool car_check(void)
{
    if (!may_ask() || !active(true)) return false;
    net_flush(40);
    return true;
}

static void bench(void)
{
    ESP_LOGW(TAG, "no supply at OBD pin 16 - on USB, never sleeping");
    bench_ms = dev_ms();
#ifdef CONFIG_LOGGER_V2X_CAPTURE
    if (cfg.car2x) v2x_bench(car_check);       /* debug capture build: asks the bus before every cycle */
#endif
    for (int i = 0, n = 0;; i++) {
        if (i % 2 == 0) car_check();               /* every 10 s */
        led_rgb(6, 3, 0);
        if (!may_ask()) {
            /* no longer asked, but Car2X tells when it is driven off */
            if (v2x_on(&cfg) && can_present()) { car.parked = true; active(true); }
            if (n++ % 12 == 0) net_flush(40);
        }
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
    bool power_on = esp_reset_reason() == ESP_RST_POWERON;
    if (power_on || esp_reset_reason() == ESP_RST_DEEPSLEEP || car.magic != MAGIC) {
        car.magic = MAGIC; car.parked = false; car.lat = car.lon = NAN;
        parking_place(false);
    }
    if (cold) {
        memset(&rtc, 0, sizeof rtc);
        rtc.magic = MAGIC;
        rtc.epoch = next_epoch();
        ESP_LOGI(TAG, "power-on, epoch %03X", (unsigned)rtc.epoch);
    }
    if (!storage_mount()) {
        /* Without a card the rounds wait packed in the flash buffer (or, with an old partition table, a few
         * minutes in RAM) for an upload. The settings then come from NVS, where the app saves them. Red three times. */
        for (int i = 0; i < 3; i++) { led_rgb(12, 0, 0); vTaskDelay(pdMS_TO_TICKS(150)); led_rgb(0, 0, 0); vTaskDelay(pdMS_TO_TICKS(350)); }
        ESP_LOGE(TAG, "no microSD card - rounds wait in the flash buffer, settings from NVS");
    }
    if (!storage_load_config(&cfg)) ESP_LOGW(TAG, "no settings yet - defaults, no upload");
    /* On USB a power-on means that the car was opened, and it may take a while until it is switched on. With Car2X the
     * wait can be shorter, as a later start is noticed anyway. */
    wait_on_s = !power_on ? WAIT_ON_S : v2x_on(&cfg) ? 60 : 120;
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
