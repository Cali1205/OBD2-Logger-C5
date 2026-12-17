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
#include <stdio.h>
#include <stdlib.h>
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
static char line[4600];
static char sline[600];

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

/* A logger on a USB socket loses its supply with the car, before it can close a running trip. So the
 * trip is copied to NVS every half minute ("<epoch> T|C <start_ms> <fields>"), and the next start closes it. */
static void keep_open(const sess_t *s)
{
    static char v[sizeof sline + 8];
    static int64_t last, kept_start; static bool kept;
    size_t n = s ? sess_peek(s, v + 4, sizeof v - 4) : 0;
    int64_t start = s && s->charge.active ? s->charge.start_ms : s ? s->trip.start_ms : -1;
    if (!n && !kept) return;
    if (n && kept && start == kept_start && dev_ms() - last < 30000) return;   /* a new trip is written at once */
    nvs_handle_t h;
    if (nvs_open("logger", NVS_READWRITE, &h) != ESP_OK) return;
    if (n) { snprintf(v, 5, "%03X", (unsigned)rtc.epoch); v[3] = ' '; nvs_set_str(h, "open", v); }
    else nvs_erase_key(h, "open");
    nvs_commit(h); nvs_close(h);
    kept = n; last = dev_ms(); kept_start = start;
}

static void close_left_open(void)
{
    static char v[sizeof sline + 8];
    size_t len = sizeof v; nvs_handle_t h;
    if (nvs_open("logger", NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_get_str(h, "open", v, &len) == ESP_OK) {
        uint32_t e = (uint32_t)strtoul(v, NULL, 16);
        if (len > 7 && v[3] == ' ' && (v[4] == 'T' || v[4] == 'C') && v[5] == ' ') {
            ESP_LOGW(TAG, "the supply went away during a %s - closed now", v[4] == 'T' ? "trip" : "charge");
            storage_set_epoch(e);                /* into that power-on's file, whose clock it uses */
            storage_append(v + 4);
            storage_rotate();
            ble_keep(e, v + 4);
        }
        nvs_erase_key(h, "open"); nvs_commit(h);
    }
    nvs_close(h);
}

/* a running trip or charge ends here: summary to the card and to the app */
static void close_sessions(sess_t *s)
{
    if (!s) return;
    while (sess_flush(s, sline, sizeof sline)) { storage_append(sline); ble_send_round(sline); }
    keep_open(s);
    ble_session(-1, -1);
}

/* The app asked for a restart (new settings, new firmware): close a running trip or charge first. */
static void restart_if_asked(sess_t *s)
{
    if (!ble_reboot_pending()) return;
    close_sessions(s);
    storage_rotate();
    ESP_LOGI(TAG, "restart asked for by the app");
    vTaskDelay(pdMS_TO_TICKS(300));              /* the "ok reboot" still has to leave */
    esp_restart();
}

/* A wait the app can cut short (ble.c wakes the main task when it wants the sniffer). */
static void nap(int64_t ms) { if (ms > 0) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(ms)); }

/* The app is connected, or the logger was just plugged in: stay up for it, at most ten minutes.
 * True when the car came back on meanwhile: then reading it again matters more than the app. */
static bool hold_for_app(void)
{
    if (!cfg.ble) return false;
    int64_t t0 = dev_ms();
    bool low = false;
    while (ble_connected() || dev_ms() - t0 < (int64_t)app_window_s * 1000) {
        if (dev_ms() - t0 > 600000) break;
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
#ifdef CONFIG_LOGGER_V2X
    if (cfg.car2x) v2x_radio_stop();             /* the upload below needs the radio */
#endif
    led_rgb(0, 0, 8);
    can_stop();
    close_sessions(s);
    ble_state(app_window_s ? "setup" : "sleep", vbat_read());
    bool back = hold_for_app();
    storage_rotate();
    if (!back) net_flush(45);                    /* arrived at home: the files go out before the car is locked */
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

/* One round: every query that is due, answers decoded into one stored line. Returns how many
 * control units answered; fills x for the trip/charge bookkeeping. */
static int read_round(uint32_t round, uint8_t *fail, bool *dropped, sample_t *x)
{
    const pf_profile_t *p = &profile_meb;
    size_t n = 0; int answered = 0;
    double soc_raw = -1;
    static char miss[700]; size_t mn = 0;   /* why values are missing: for the app, not the card */
    memset(x, 0, sizeof *x);
    line[0] = 0;
    x->dev_ms = dev_ms();
    for (size_t qi = 0; qi < p->nqueries; qi++) {
        const pf_query_t *q = &p->queries[qi];
        /* a dropped unit is asked again every 12th round: some only wake a while after the car starts */
        if ((dropped[qi] && round % 12 != 0) || (q->rarely && round % q->rarely != 0)) continue;
        const uint8_t *pl; size_t pn;
        int r = can_query(&p->addrs[q->addr], q->req, (uint8_t)cfg.can_pad, &pl, &pn);
        if (r != Q_OK) {
            if (r == Q_NEGATIVE) answered++;     /* the unit is there, it just does not know this identifier */
            /* The charge level is the first query. Without an answer to it the car is asleep or the
             * bus is not there: do not fire the other eighty at it. */
            if (q->required) return answered;
            if (!dropped[qi] && ++fail[qi] >= 3) { dropped[qi] = true; ESP_LOGW(TAG, "%s: no answer three times - asked only once a minute now", q->vals[0].name); }
            if (mn < sizeof miss - 64)
                mn += snprintf(miss + mn, sizeof miss - mn, "%s%s=%s%s", mn ? "," : "", q->vals[0].name,
                               r == Q_NEGATIVE ? "refused" : r == Q_TX_FAILED ? "txfail" : "none", dropped[qi] ? "-dropped" : "");
            continue;
        }
        answered++; fail[qi] = 0; dropped[qi] = false;
        for (uint8_t k = 0; k < q->nvals; k++) {
            double v;
            if (!pf_decode(&q->vals[k], pl, pn, &v)) continue;
            const char *nm = q->vals[k].name;
            n = lp_field_prec(line, sizeof line, n, nm, v, q->vals[k].put > 3 ? q->vals[k].put : 3);
            if (!strcmp(nm, "soc_raw")) soc_raw = v;
            else if (!strcmp(nm, "speed_kmh")) { x->speed = v; x->has_speed = true; }
            else if (!strcmp(nm, "current_a")) { x->current_a = v; x->has_current = true; }
            else if (!strcmp(nm, "voltage_v")) { x->voltage_v = v; x->has_voltage = true; }
            else if (!strcmp(nm, "odometer_km")) { x->odo = v; x->has_odo = true; }
            else if (!strcmp(nm, "discharge_kwh")) { x->dis_kwh = v; x->has_dis = true; }
            else if (!strcmp(nm, "charged_kwh")) { x->chg_kwh = v; x->has_chg = true; }
            else if (!strcmp(nm, "outside_temp_c")) { x->outside_c = v; x->has_temp = true; }
            else if (!strcmp(nm, "gps_lat")) x->lat = v;
            else if (!strcmp(nm, "gps_lon")) { x->lon = v; x->has_gps = true; }   /* pf_decode gives both or neither */
        }
    }
    if (mn) ble_say("miss %lld %s", (long long)x->dev_ms, miss);
    if (soc_raw < 0) return answered;
    double bms = meb_soc_bms(soc_raw);
    x->soc = meb_soc_hmi(bms); x->has_soc = true;
    n = lp_field(line, sizeof line, n, "soc_bms_pct", bms);
    n = lp_field(line, sizeof line, n, "soc_pct", x->soc);
    if (x->has_current && x->has_voltage) n = lp_field(line, sizeof line, n, "power_kw", x->current_a * x->voltage_v / 1000.0);
    n = lp_field(line, sizeof line, n, "vbat_v", vbat_read());
#ifdef CONFIG_LOGGER_V2X
    if (cfg.car2x) n = v2x_round_fields(line, sizeof line, n);
#endif

    static char stored[sizeof line + 32];
    snprintf(stored, sizeof stored, "S %lld %s", (long long)x->dev_ms, line);
    if (!storage_append(stored) && storage_has_card()) ESP_LOGE(TAG, "card write failed");
    ble_send_round(stored);
    return answered;
}

/* The car's own clock (OCU, 22 22 B3, UTC) as a time reference: drives without WLAN or app can be
 * dated too. Like the server's Date header, one reference per ten minutes. */
static void car_clock(void)
{
    static const pf_addr_t ocu = { "OCU", 0x17FC00BAu, 0x17FE00BAu, true };
    static const uint8_t req[3] = { 0x22, 0x22, 0xB3 };
    static int64_t last = -1;
    if (last >= 0 && dev_ms() - last < 600000) return;
    const uint8_t *pl; size_t pn;
    int64_t t = dev_ms();
    last = t;                                   /* also after a failure: no timeout in every round */
    if (can_query(&ocu, req, (uint8_t)cfg.can_pad, &pl, &pn) != Q_OK) return;
    int64_t utc = meb_car_utc_ms(pl, pn);
    /* the OCU answers but has no time yet (just woke): ask again in 30 s, a short trip needs it early */
    if (utc < 0) { ESP_LOGW(TAG, "car clock not set yet"); last = t - 570000; return; }
    storage_add_sync(rtc.epoch, (t + dev_ms()) / 2, utc);    /* the answer took a while (response pending) */
}

/* usb: powered from USB with a working transceiver (test set-up, or the bench). There is no voltage
 * to go by, so it never sleeps; it returns once the bus stays silent, true if a car answered. */
static bool active_usb_exit(sess_t *sess, bool heard)
{
    can_stop();
#ifdef CONFIG_LOGGER_V2X
    if (cfg.car2x) v2x_radio_stop();
#endif
    close_sessions(sess);
    return heard;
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
#ifdef CONFIG_LOGGER_V2X
    /* On 12 V start Car2X at once; on USB wait until a car actually answers so probing does not toggle the radio */
    if (cfg.car2x && !usb) v2x_radio_start();
    int64_t still_since = -1, last_window = dev_ms();
    bool v2x_window_open = false;
#endif
    int64_t last_busy = dev_ms();
    int silent = 0;
    bool heard = false;
    for (uint32_t round = 0;; round++) {
        int64_t t0 = dev_ms();
        sample_t x;
        restart_if_asked(&sess);
        if (ble_sniff_wanted()) {
            /* two testers asking at once confuse the control units: the logger steps back while the other one works */
            can_stop();
            sniff_ble(cfg.v_awake);
            if (!can_start()) { if (usb) return active_usb_exit(&sess, heard); go_to_sleep(&sess); }
            last_busy = dev_ms(); silent = 0;
        }
        if (!usb) ble_state("active", vbat_read());
        led_rgb(0, 6, 0);
        int answered = read_round(round, fail, dropped, &x);
        led_rgb(0, 0, 0);
        if (usb && answered) {
            ble_state("usb", vbat_read());
#ifdef CONFIG_LOGGER_V2X
            if (cfg.car2x && !heard) v2x_radio_start();
#endif
        }
        heard = heard || answered;
        /* on USB a bus that never answered is not worth three rounds: back to waiting */
        if (usb && !answered && (!heard || silent >= 2)) {
            ESP_LOGI(TAG, "USB: transceiver powered, %s", heard ? "the car stopped answering" : "no car answering");
            return active_usb_exit(&sess, heard);
        }
        if (x.has_soc) {
            car_clock();
            net_report(&x, sess.charge.active);
            size_t n;
            while ((n = sess_feed(&sess, &x, sline, sizeof sline))) { storage_append(sline); ble_send_round(sline); ESP_LOGI(TAG, "%s", sline); }
            ble_session(sess.trip.active ? sess.trip.start_ms : -1, sess.charge.active ? sess.charge.start_ms : -1);
            keep_open(&sess);
#ifdef CONFIG_LOGGER_V2X
            if (cfg.car2x) {
                /* the own car is the sender where OBD puts the car; standing 15 s: a WLAN window, at most every two
                 * minutes. Only Car2X pauses for it: the rounds go on. */
                v2x_car(x.has_gps ? x.lat : NAN, x.has_gps ? x.lon : NAN, x.has_speed ? x.speed : NAN);
                bool still = x.has_speed && x.speed < 1;
                if (!still) still_since = -1;
                else if (still_since < 0) still_since = dev_ms();
                /* below upload_fill_pct the drive goes up at home; from upload_force_pct on also while moving */
                int fill = storage_fill_pct();
                bool stop = still && dev_ms() - still_since >= 15000 && fill >= cfg.upload_fill_pct;
                bool force = cfg.upload_force_pct && fill >= cfg.upload_force_pct;
                if (!v2x_window_open && (stop || force) && dev_ms() - last_window >= 120000) v2x_window_begin(true);
            }
#endif
        }
#ifdef CONFIG_LOGGER_V2X
        /* an open WLAN window closes when its attempt is over; the two minutes count from then */
        if (cfg.car2x && (v2x_window_open = v2x_window_poll())) last_window = dev_ms();
#endif
        silent = answered ? 0 : silent + 1;
        if (sess_busy(&sess, dev_ms())) last_busy = dev_ms();

        bool idle = dev_ms() - last_busy > (int64_t)cfg.quiet_after_s * 1000;
        if (silent >= 3 || idle) {
            /* Stop asking. If the car was only awake because of us it now falls asleep and the
             * voltage drops; if it is awake on its own the voltage stays up and we carry on. */
            can_stop();
            if (silent < 3 || usb || vbat_read() >= cfg.v_awake) {
                ESP_LOGI(TAG, "nothing happening - leaving the bus alone for %d s", cfg.quiet_len_s);
                ble_state("quiet", vbat_read());
                nap(cfg.quiet_len_s * 1000LL);
            }
            double v = vbat_read();
            if (!usb && v < cfg.v_awake) { ESP_LOGI(TAG, "%.2f V - the car is off", v); go_to_sleep(&sess); }
            if (!can_start()) { if (usb) return active_usb_exit(&sess, heard); go_to_sleep(&sess); }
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
        if (vbat_read() > 6.0) esp_restart();
    }
}

#ifdef CONFIG_LOGGER_CAN_TEST
/* Test build: no card, no WLAN, no sleep, no voltage check. Asks every query once per round and
 * prints the outcome of each on the serial console. */
#define TLOGI(...) do { ESP_LOGI(TAG, __VA_ARGS__); web_log(__VA_ARGS__); } while (0)
#define TLOGW(...) do { ESP_LOGW(TAG, __VA_ARGS__); web_log(__VA_ARGS__); } while (0)
#define TLOGE(...) do { ESP_LOGE(TAG, __VA_ARGS__); web_log(__VA_ARGS__); } while (0)
static void can_test(void)
{
    web_start();
    const pf_profile_t *p = &profile_meb;
    TLOGW("CAN TEST - no card, no sleep; %u queries per round", (unsigned)p->nqueries);
    if (!can_start()) { for (;;) { TLOGE("CAN did not start"); vTaskDelay(pdMS_TO_TICKS(5000)); } }
    for (uint32_t round = 1;; round++) {
        int ok = 0, neg = 0, none = 0;
        led_rgb(0, 6, 0);
        for (size_t qi = 0; qi < p->nqueries; qi++) {
            const pf_query_t *q = &p->queries[qi];
            const pf_addr_t *a = &p->addrs[q->addr];
            const uint8_t *pl; size_t pn;
            int r = can_query(a, q->req, (uint8_t)cfg.can_pad, &pl, &pn);
            if (r == Q_OK) {
                ok++;
                char b[160]; size_t n = 0; b[0] = 0;
                for (uint8_t k = 0; k < q->nvals && n < sizeof b - 40; k++) {
                    double v;
                    if (pf_decode(&q->vals[k], pl, pn, &v)) n += snprintf(b + n, sizeof b - n, " %s=%.3f", q->vals[k].name, v);
                }
                TLOGI("%s %02X%02X%02X OK%s", a->name, q->req[0], q->req[1], q->req[2], b);
            } else if (r == Q_NEGATIVE) {
                neg++;
                TLOGW("%s %02X%02X%02X negative response", a->name, q->req[0], q->req[1], q->req[2]);
            } else {
                none++;
                TLOGW("%s %02X%02X%02X %s", a->name, q->req[0], q->req[1], q->req[2], r == Q_TX_FAILED ? "TX FAILED (no ACK on the bus?)" : "no answer");
                if (q->required) break;     /* car asleep or bus not connected: do not fire the rest */
            }
        }
        led_rgb(0, 0, 0);
        web_round(round, ok, neg, none);
        TLOGI("round %u: %d ok, %d negative, %d silent", (unsigned)round, ok, neg, none);
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}
#endif

void app_main(void)
{
    power_init();
#ifdef CONFIG_LOGGER_CAN_TEST
    nvs_flash_init();
    led_init();
    cfg_defaults(&cfg);
    can_test();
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
    ota_confirm();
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
        ble_start(&cfg, v < 6.0 ? -1 : cold ? 300 : 0, rtc.epoch);
        ble_state("boot", v);
        if (cold) app_window_s = 120;
    }
    ESP_LOGI(TAG, "pin 16: %.2f V, vehicle %s, %u queries%s", v, cfg.vehicle, (unsigned)profile_meb.nqueries, cfg.car2x ? ", Car2X on" : "");

    if (v < 6.0) bench();
    if (parked_upload || v < cfg.v_awake) go_to_sleep(NULL);      /* parked: one upload attempt, then back to sleep */
    active(false);
}
