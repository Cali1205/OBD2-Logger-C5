/* The logger's real main loop (app_main.c, obd_round.c, trips.c) against a simulated car. The point: a locked
 * car gets no request, whatever happens, and no drive is lost. Its behaviour is as recorded: the consumers go
 * when it is switched off, the speed 190 s later, mode 1 after 315 s; on, it sends Car2X messages. */
#include <setjmp.h>
#include <stdarg.h>
#include "../../main/app_main.c"
#undef TAG
#define TAG tag_round
#include "../../main/obd_round.c"
#undef TAG
#define TAG tag_trips
#include "../../main/trips.c"
#include "v2x.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", name, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---------------------------------------------------------------- the car */
enum { OFF, ON, DRIVE, LIGHT, JAM_NO_ANSWER, CHARGE, TOPUP, ASLEEP, PLUG };     /* TOPUP: of the 12 V battery; PLUG: power-on of the logger */
#define L 0x100                                                                 /* locked */
#define MUTE 0x200                                                              /* the unit with gear and consumers does not answer */
#define NOGPS 0x400
#define CARS 0x800                                                              /* another car with Car2X passes every minute */
typedef struct { int s, state; } step_t;
static const char *name;
static const step_t *script;
static bool usb, wlan;
static int64_t now, step_t0, off_t0, last_msg;
static double odo, lat, alt;
static enum { DONE = 1, RESTART, SLEEP, POWER } why;
static jmp_buf boot;
static bool verbose;
/* what happened */
static int scans_off, locked_asks, locked_rounds, asks, trips, driven_rounds, drive_s, windows, uploads, says_unreachable;
static int64_t last_locked_ask;
static double trip_km;
static char stored_trip[700];
/* what the app does: at this time (s) this */
static struct { int at; char what; } app;
static bool want_reboot, want_dtc, want_sniff;
static int sniff_s = 60;
static char state[16];

static int st(void) { return script->state & 0xFF; }
static int64_t passing;
static bool on(void) { return st() == ON || st() == DRIVE || st() == LIGHT || st() == JAM_NO_ANSWER; }

static bool pending; static int64_t window_t0 = -1, flush_t0 = -1;
static bool radio, v2x_parked, v2x_off_road;
static v2x_park_t park;

static void tick(int64_t ms)
{
    for (int64_t end = now + ms; now < end;) {
        int64_t dt = end - now < 100 ? end - now : 100;
        now += dt;
        while (now - step_t0 >= script->s * 1000LL) {
            bool was = on();
            step_t0 += script->s * 1000LL; script++;
            if (!script->s) longjmp(boot, DONE);
            if (was && !on()) off_t0 = step_t0;
            if (st() == PLUG) { off_t0 = now - 1000000; longjmp(boot, POWER); }
        }
        if (st() == DRIVE) { odo += dt / 1000.0 * 50 / 3600; lat += dt / 1000.0 * 50 / 3.6 / 111195; alt += dt / 1000.0; }
        if (app.what && now >= app.at * 1000LL) {
            if (app.what == 'r') want_reboot = true;
            if (app.what == 'd') { if (!strcmp(state, "active") || !strcmp(state, "usb")) want_dtc = true; else says_unreachable++; }
            if (app.what == 's') want_sniff = true;
            app.what = 0;
        }
        if (window_t0 >= 0 && now - window_t0 > 20000) { window_t0 = -1; if (wlan) { pending = false; uploads++; } }
        if (flush_t0 >= 0 && now - flush_t0 > 20000) { flush_t0 = -1; if (wlan) { pending = false; uploads++; } }
        if (radio && window_t0 < 0 && now - last_msg >= 700) {                  /* also while sniffing: the app may be gone */
            last_msg = now;
            v2x_msg_t m = { .has_pos = true, .mac = { 1 }, .lat = lat, .lon = 9.18, .speed_kmh = st() == DRIVE ? 50 : 0 };
            if (on() && v2x_parked && v2x_drove_off(&park, &m, -57)) v2x_off_road = true;
            passing = (now / 1000) % 60;                                        /* 50 km/h, beside the car at second 10 */
            m.mac[0] = 2; m.speed_kmh = 50; m.lat = lat + (double)(passing - 10) * 50 / 3.6 / 111195;
            if ((script->state & CARS) && passing < 20 && v2x_parked && v2x_drove_off(&park, &m, llabs(passing - 10) < 5 ? -60 : -80)) v2x_off_road = true;
        }
    }
}

int can_query(const pf_addr_t *a, const uint8_t *req, uint8_t n, const uint8_t **pl, size_t *pn)
{
    static uint8_t b[40];
    (void)a;
    asks++;
    if (script->state & L) { locked_asks++; if (now - last_locked_ask > 700) locked_rounds++; last_locked_ask = now; }
    if (st() == ASLEEP || st() == PLUG || st() == JAM_NO_ANSWER) { tick(150); return Q_NO_ANSWER; }
    tick(15);
    memset(b, 0, sizeof b); *pl = b; *pn = 1;
    int64_t off = on() ? 0 : now - off_t0;
    int mode = st() == CHARGE ? 4 : on() || off < 315000 ? 1 : 0;
    if (req[0] == 0x19 && !on()) scans_off++;
    if (n > 3) return Q_NEGATIVE;
    if ((script->state & MUTE) && (req[1] == 0x03 || req[1] == 0x21)) { tick(135); return Q_NO_ANSWER; }
    if ((script->state & NOGPS) && req[1] == 0x24) return Q_NEGATIVE;
    switch (req[0] << 16 | req[1] << 8 | req[2]) {
    case 0x22028C: b[0] = 180; return Q_OK;                                                        /* soc_raw */
    case 0x227448: b[0] = (uint8_t)mode; return Q_OK;
    case 0x22F40D: b[0] = st() == DRIVE ? 50 : off > 190000 ? 0xFF : 0; return Q_OK;               /* speed */
    case 0x220364: b[1] = on() ? 25 : 2; *pn = 2; return Q_OK;                                     /* consumers, 0.1 kW */
    case 0x22210E: b[1] = st() == DRIVE || st() == LIGHT ? 5 : 8; *pn = 2; return Q_OK;            /* gear */
    case 0x22295A: { int o = (int)odo; b[0] = (uint8_t)(o >> 16); b[1] = (uint8_t)(o >> 8); b[2] = (uint8_t)o; *pn = 3; return Q_OK; }
    case 0x222430: {
        double m = (lat - 48) * 60, s = (m - (int)m) * 60; int e = (int)(alt + 501 + 48);
        snprintf((char *)b, 14, "9\xB0" "10'48.0\"E"); snprintf((char *)b + 14, 14, "48\xB0%d'%.1f\"N", (int)m, s);
        b[28] = (uint8_t)(e >> 8); b[29] = (uint8_t)e; *pn = 30; return Q_OK;
    }
    case 0x2222B3: { static const uint8_t t[7] = { 1, 26, 12, 25, 12, 0, 0 }; memcpy(b, t, 7); *pn = 7; return Q_OK; }
    default: return Q_NEGATIVE;
    }
}

/* ---------------------------------------------------------------- the rest of the logger */
void sim_log(const char *fmt, ...) { if (!verbose) return; va_list ap; va_start(ap, fmt); printf("%7.1f ", now / 1000.0); vprintf(fmt, ap); puts(""); va_end(ap); }
void power_init(void) {}
double vbat_read(void)
{
    if (usb) return 0;
    if (on()) return 14.9;
    if (st() == CHARGE || st() == TOPUP) return 13.43;
    return st() == OFF && now - off_t0 < 315000 ? 13.44 : 12.3;
}
int64_t dev_ms(void) { return now; }
void deep_sleep_s(int s) { tick(s * 1000LL); longjmp(boot, SLEEP); }
void esp_restart(void) { tick(1500); longjmp(boot, RESTART); }
esp_reset_reason_t esp_reset_reason(void) { return why == SLEEP ? ESP_RST_DEEPSLEEP : why == RESTART ? ESP_RST_SW : ESP_RST_POWERON; }
void vTaskDelay(int64_t ms) { tick(ms); }
int ulTaskNotifyTake(int c, int64_t ms) { (void)c; tick(ms); return 0; }
void led_init(void) {}
void led_rgb(uint8_t r, uint8_t g, uint8_t b) { (void)r; (void)g; (void)b; }
bool can_start(uint8_t p) { (void)p; return true; }
void can_stop(void) {}
bool can_present(void) { return true; }
bool storage_mount(void) { return true; }
void storage_unmount(void) {}
static bool cfg_car2x;
bool storage_load_config(cfg_t *c) { c->car2x = cfg_car2x; return true; }
bool storage_has_card(void) { return false; }
bool storage_durable(void) { return true; }
void storage_set_epoch(uint32_t e) { (void)e; }
bool storage_append(const char *l)
{
    pending = true;
    if (l[0] == 'S' && st() == DRIVE) driven_rounds++;
    if (l[0] == 'T') { trips++; snprintf(stored_trip, sizeof stored_trip, "%s", l); const char *d = strstr(l, "distance_km="); if (d) trip_km += atof(d + 12); }
    return true;
}
void storage_rotate(void) {}
bool storage_pending(void) { return pending; }
int storage_fill_pct(void) { return 0; }
void storage_add_sync(uint32_t e, int64_t d, int64_t u) { (void)e; (void)d; (void)u; }
int64_t storage_utc_offset(void) { return 0; }
void net_start(const cfg_t *c, uint32_t e) { (void)c; (void)e; }
void net_flush(int s) { flush_t0 = now; for (int i = 0; i < s * 5 && flush_t0 >= 0; i++) tick(200); }
bool net_flush_done(void) { return flush_t0 < 0; }
uint32_t net_batches(void) { return (uint32_t)uploads; }
void net_stop(void) {}
void net_report(const sample_t *x, bool c) { (void)x; (void)c; }
void ble_start(cfg_t *c, int w, uint32_t e) { (void)c; (void)w; (void)e; }
void ble_stop(void) {}
bool ble_connected(void) { return false; }
bool ble_reboot_pending(void) { return want_reboot; }
bool ble_dtc_take(void) { bool w = want_dtc; want_dtc = false; return w; }
void ble_dtc_drop(void) { if (ble_dtc_take()) says_unreachable++; }
void ble_state(const char *s, double v) { (void)v; if (strcmp(s, state)) sim_log("state %s", s); snprintf(state, sizeof state, "%s", s); }
void ble_session(int64_t a, int64_t b) { (void)a; (void)b; }
void ble_keep(uint32_t e, const char *s) { (void)e; (void)s; }
void ble_send_round(const char *s) { (void)s; }
void ble_say(const char *f, ...) { (void)f; }
bool ble_sniff_wanted(void) { return want_sniff; }
void sniff_ble(double v) { (void)v; tick(sniff_s * 1000); want_sniff = false; }
void ota_confirm(void) {}
void v2x_radio_start(void) { radio = true; }
void v2x_radio_stop(void) { radio = false; window_t0 = -1; }
void v2x_car(double la, double lo, double k) { (void)la; (void)lo; (void)k; v2x_parked = false; }
void v2x_park(void) { park = (v2x_park_t){ 0 }; v2x_parked = true; v2x_off_road = false; }
bool v2x_driven_off(void) { return v2x_off_road; }
void v2x_window_begin(bool road) { (void)road; if (window_t0 < 0) { window_t0 = now; windows++; } }
bool v2x_window_poll(void) { return window_t0 >= 0; }
size_t v2x_round_fields(char *l, size_t c, size_t n) { (void)l; (void)c; return n; }

static char nvs_open_trip[700]; static uint32_t nvs_epoch;
esp_err_t nvs_flash_init(void) { return ESP_OK; }
esp_err_t nvs_flash_erase(void) { return ESP_OK; }
esp_err_t nvs_open(const char *n, int m, nvs_handle_t *h) { (void)n; (void)m; *h = 1; return ESP_OK; }
void nvs_close(nvs_handle_t h) { (void)h; }
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }
esp_err_t nvs_get_u32(nvs_handle_t h, const char *k, uint32_t *v) { (void)h; (void)k; *v = nvs_epoch; return ESP_OK; }
esp_err_t nvs_set_u32(nvs_handle_t h, const char *k, uint32_t v) { (void)h; (void)k; nvs_epoch = v; return ESP_OK; }
esp_err_t nvs_set_str(nvs_handle_t h, const char *k, const char *v) { (void)h; (void)k; snprintf(nvs_open_trip, sizeof nvs_open_trip, "%s", v); return ESP_OK; }
esp_err_t nvs_erase_key(nvs_handle_t h, const char *k) { (void)h; (void)k; nvs_open_trip[0] = 0; return ESP_OK; }
esp_err_t nvs_get_str(nvs_handle_t h, const char *k, char *v, size_t *n)
{
    (void)h; (void)k;
    if (!nvs_open_trip[0]) return ESP_ERR_NVS_NOT_FOUND;
    *n = (size_t)snprintf(v, *n, "%s", nvs_open_trip) + 1;
    return ESP_OK;
}

/* ---------------------------------------------------------------- */
static void drive(const char *what, const step_t *s, bool on_usb, bool car2x, bool with_wlan, int at, char app_does)
{
    name = what; script = s; usb = on_usb; cfg_car2x = car2x; wlan = with_wlan; app.at = at; app.what = app_does;
    now = 1000; step_t0 = now; off_t0 = now - 1000000; last_msg = 0; odo = 1000; lat = 48.5; alt = 400;
    scans_off = locked_asks = locked_rounds = asks = trips = driven_rounds = windows = uploads = says_unreachable = 0; trip_km = 0; drive_s = 0; last_locked_ask = -10000;
    pending = want_reboot = want_dtc = want_sniff = false; nvs_open_trip[0] = 0; stored_trip[0] = 0;
    for (const step_t *p = s; p->s; p++) if ((p->state & 0xFF) == DRIVE) drive_s += p->s;
    if (verbose) printf("--- %s\n", what);
    volatile int again = POWER;
    car_off = MAGIC;                                     /* RTC memory after a power-on: anything */
    int j = setjmp(boot);
    if (j) again = j;
    if (again == DONE) return;
    why = again;
    if (why == POWER) car_off = MAGIC;
    if (why != SLEEP) memset(&rtc, 0, sizeof rtc);       /* what the chip's start does to .data */
    want_reboot = false; radio = v2x_parked = v2x_off_road = false; window_t0 = flush_t0 = -1; app_window_s = 0;
    app_main();
}

/* of the rounds a drive could have (one in 5 s), in percent */
static int seen_pct(void) { return drive_s ? driven_rounds * 500 / drive_s : 100; }

int main(int argc, char **argv)
{
    verbose = argc > 1 && argv[1];
    const bool USB = true, V12 = false;
    #define S(...) ((const step_t[]){ __VA_ARGS__, { 0, 0 } })
    #define COMMUTE { 20, OFF }, { 20, ON }, { 600, DRIVE }, { 60, LIGHT }, { 300, DRIVE }, { 5, ON }, { 12, OFF }

    for (int car2x = 0; car2x < 2; car2x++) {
        drive("a drive, then locked with the socket still on", S(COMMUTE, { 7200, OFF | L }), USB, car2x, true, 0, 0);
        CHECK(!locked_asks && trips == 1 && seen_pct() > 95 && uploads, "asked %d, trips %d, seen %d %%, uploads %d", locked_asks, trips, seen_pct(), uploads);
        drive("plugged in and locked", S(COMMUTE, { 7200, CHARGE | L }), USB, car2x, true, 0, 0);
        CHECK(!locked_asks && trips == 1, "asked %d, trips %d", locked_asks, trips);
        drive("no WLAN for hours", S(COMMUTE, { 7200, OFF | L }), USB, car2x, false, 0, 0);
        CHECK(!locked_asks && !uploads, "asked %d", locked_asks);
        drive("restart by the app while locked", S(COMMUTE, { 3600, OFF | L }), USB, car2x, true, 1500, 'r');
        CHECK(!locked_asks && trips == 1, "asked %d, trips %d", locked_asks, trips);
        drive("fault codes asked for while locked", S(COMMUTE, { 3600, OFF | L }), USB, car2x, true, 1500, 'd');
        CHECK(!locked_asks && says_unreachable == 1, "asked %d, told %d", locked_asks, says_unreachable);
        drive("sniffer while locked", S(COMMUTE, { 3600, OFF | L }), USB, car2x, true, 1500, 's');
        CHECK(!locked_asks, "asked %d", locked_asks);
        drive("locked nine seconds after the switching off", S({ 20, ON }, { 603, DRIVE }, { 9, OFF }, { 3600, OFF | L }), USB, car2x, true, 0, 0);
        CHECK(!locked_asks && trips == 1, "asked %d, trips %d", locked_asks, trips);
        drive("the same, five seconds earlier", S({ 20, ON }, { 598, DRIVE }, { 9, OFF }, { 3600, OFF | L }), USB, car2x, true, 0, 0);
        CHECK(!locked_asks && trips == 1, "asked %d, trips %d", locked_asks, trips);
        drive("restart by the app, opened but never switched on", S({ 20, OFF }, { 7200, OFF | L }), USB, car2x, true, 1500, 'r');
        CHECK(now - last_locked_ask > 3600000, "asked again after the restart");
        sniff_s = 900;
        drive("sniffer while driving, locked meanwhile", S(COMMUTE, { 3600, OFF | L }), USB, car2x, true, 300, 's');
        CHECK(!locked_asks && trips == 1, "asked %d, trips %d", locked_asks, trips);
        drive("12 V: the same", S(COMMUTE, { 3600, OFF | L }), V12, car2x, true, 300, 's');
        CHECK(!locked_asks && trips == 1, "asked %d, trips %d", locked_asks, trips);
        sniff_s = 60;
        for (int at = 1000; at < 1012; at++) {               /* switched off at 1006 s, locked at 1018 s */
            drive("restart by the app around the switching off", S(COMMUTE, { 3600, OFF | L }), USB, car2x, true, at, 'r');
            CHECK(!locked_asks && trips == 1, "at %d s: asked %d, trips %d", at, locked_asks, trips);
            drive("fault codes asked for around the switching off", S(COMMUTE, { 3600, OFF | L }), USB, car2x, true, at, 'd');
            CHECK(!locked_asks && !scans_off, "at %d s: asked %d, scanned %d", at, locked_asks, scans_off);
        }
        drive("gear and consumers silent for the whole drive", S({ 20, ON }, { 600, DRIVE | MUTE }, { 12, OFF | MUTE }, { 3600, OFF | L | MUTE }), USB, car2x, true, 0, 0);
        CHECK(!locked_asks && trips == 1 && seen_pct() > 95, "asked %d, trips %d, seen %d %%", locked_asks, trips, seen_pct());
        drive("silent from the switching off on", S({ 20, ON }, { 600, DRIVE }, { 40, OFF | MUTE }, { 3600, OFF | L | MUTE }), USB, car2x, true, 0, 0);
        CHECK(!locked_asks && trips == 1, "asked %d, trips %d", locked_asks, trips);
        drive("no position at the end of the drive, other cars pass", S({ 20, ON }, { 300, DRIVE }, { 100, DRIVE | NOGPS }, { 12, OFF | NOGPS }, { 3600, OFF | L | NOGPS | CARS }), USB, car2x, true, 0, 0);
        CHECK(!locked_asks && trips == 1, "asked %d, trips %d", locked_asks, trips);
        drive("opened and locked again, other cars pass", S(COMMUTE, { 600, DRIVE }, { 1, PLUG }, { 20, OFF | NOGPS }, { 3600, OFF | L | NOGPS | CARS }), USB, car2x, true, 0, 0);
        CHECK(locked_rounds <= (car2x ? 10 : 22), "%d rounds", locked_rounds);
        drive("12 V: tops up its battery, other cars pass", S(COMMUTE, { 7200, OFF | L | NOGPS }, { 1800, TOPUP | L | NOGPS | CARS }), V12, car2x, true, 0, 0);
        CHECK(locked_rounds <= 2, "%d rounds", locked_rounds);
        drive("silent from the switching off on, locked at once", S({ 20, ON }, { 600, DRIVE }, { 12, OFF | MUTE }, { 3600, OFF | L | MUTE }), USB, car2x, true, 0, 0);
        CHECK(!locked_asks && trips == 1, "asked %d, trips %d", locked_asks, trips);
        for (int lead = 300; lead < 360; lead += 10) {        /* silent units are asked only once a minute: at any time in it */
            drive("gear and consumers silent for a while, then a traffic light", S({ 20, ON }, { lead, DRIVE }, { 22, DRIVE | MUTE }, { 5, DRIVE }, { 40, LIGHT }, { 300, DRIVE }, { 12, OFF }, { 3600, OFF | L }), USB, car2x, true, 0, 0);
            CHECK(!locked_asks && trips == 1 && seen_pct() > 95, "%d s: asked %d, trips %d, seen %d %%", lead, locked_asks, trips, seen_pct());
        }
        drive("waiting in P with the heating on", S({ 20, ON }, { 300, DRIVE }, { 200, ON }, { 300, DRIVE }, { 12, OFF }, { 3600, OFF | L }), USB, car2x, true, 0, 0);
        CHECK(!locked_asks && trips == 1 && seen_pct() > 95, "asked %d, trips %d, seen %d %%", locked_asks, trips, seen_pct());
        drive("the car's bus silent for twenty seconds at a light", S({ 20, ON }, { 300, DRIVE }, { 20, LIGHT }, { 20, JAM_NO_ANSWER }, { 300, DRIVE }, { 12, OFF }, { 3600, OFF | L }), USB, car2x, true, 0, 0);
        CHECK(!locked_asks && trips == 1 && seen_pct() > 95, "asked %d, trips %d, seen %d %%", locked_asks, trips, seen_pct());
        drive("the power goes with the car, twice", S(COMMUTE, { 1, PLUG }, COMMUTE, { 1, PLUG }, { 300, OFF }), USB, car2x, false, 0, 0);
        CHECK(trips == 2 && seen_pct() > 95 && fabs(trip_km - 25) <= 1, "trips %d, %.1f km, seen %d %%", trips, trip_km, seen_pct());
        int dur = 0; const char *d = strstr(stored_trip, "duration_s=");
        if (d) dur = atoi(d + 11);
        CHECK(dur >= 953 && dur <= 961, "the summary misses the end: %d s", dur);        /* 960 s from the first to the last movement */
        drive("12 V: a drive, a night, a drive", S(COMMUTE, { 36000, OFF | L }, COMMUTE, { 7200, OFF | L }), V12, car2x, true, 0, 0);
        CHECK(!locked_asks && trips == 2 && seen_pct() > 90, "asked %d, trips %d, seen %d %%", locked_asks, trips, seen_pct());
        drive("12 V: plugged in and locked", S(COMMUTE, { 7200, CHARGE | L }, { 3600, OFF | L }), V12, car2x, true, 0, 0);
        CHECK(!locked_asks && trips == 1, "asked %d, trips %d", locked_asks, trips);
        /* not avoidable: the voltage rises, and only an answer tells that it is for charging */
        drive("12 V: starts to charge at night", S({ 600, ASLEEP | L }, { 7200, CHARGE | L }), V12, car2x, true, 0, 0);
        CHECK(locked_rounds <= 2, "%d rounds", locked_rounds);
        drive("12 V: tops up its battery at night", S({ 600, ASLEEP | L }, { 1800, TOPUP | L }, { 600, ASLEEP | L }), V12, car2x, true, 0, 0);
        CHECK(locked_rounds <= 2, "%d rounds", locked_rounds);
        /* neither is this one: opened, not switched on, locked again with the socket still on. Not longer than WAIT_ON_S */
        drive("opened and locked again", S({ 20, OFF }, { 7200, OFF | L }), USB, car2x, true, 0, 0);
        CHECK(locked_rounds <= (car2x ? 10 : 22), "%d rounds", locked_rounds);
        drive("no car at all", S({ 7200, ASLEEP }), USB, car2x, true, 0, 0);
        CHECK(asks <= (car2x ? 14 : 26), "asked %d", asks);         /* two requests per attempt, one attempt in 10 s */
        drive("no car yet, and no WLAN", S({ 45, ASLEEP }, { 20, ON }, { 600, DRIVE }, { 12, OFF }, { 3600, OFF | L }), USB, car2x, false, 0, 0);
        CHECK(!locked_asks && trips == 1 && seen_pct() > 95, "asked %d, trips %d, seen %d %%", locked_asks, trips, seen_pct());
    }
    drive("off for half a minute, then on", S({ 20, ON }, { 300, DRIVE }, { 30, OFF }, { 10, ON }, { 900, DRIVE }, { 12, OFF }, { 3600, OFF | L }), USB, true, true, 0, 0);
    CHECK(!locked_asks && trips == 1 && seen_pct() > 93 && fabs(trip_km - 16.6) <= 1, "asked %d, trips %d, %.1f km, seen %d %%", locked_asks, trips, trip_km, seen_pct());
    for (int stop = 8; stop < 100; stop += 7) {
        drive("a stop, no WLAN", S({ 20, ON }, { 300, DRIVE }, { stop, OFF }, { 5, ON }, { 900, DRIVE }, { 12, OFF }, { 3600, OFF | L }), USB, true, false, 0, 0);
        CHECK(!locked_asks && trips == 1 && seen_pct() > 90, "%d s: asked %d, trips %d, seen %d %%", stop, locked_asks, trips, seen_pct());
    }
    drive("an hour in a shop, the socket still on", S(COMMUTE, { 3600, OFF | L }, COMMUTE, { 3600, OFF | L }), USB, true, true, 0, 0);
    CHECK(!locked_asks && trips == 2 && seen_pct() > 90, "asked %d, trips %d, seen %d %%", locked_asks, trips, seen_pct());
    drive("the same after a restart by the app", S(COMMUTE, { 3600, OFF | L }, COMMUTE, { 3600, OFF | L }), USB, true, true, 1500, 'r');
    CHECK(!locked_asks && trips == 2 && seen_pct() > 90, "asked %d, trips %d, seen %d %%", locked_asks, trips, seen_pct());
    drive("no WLAN: the search for it does not hide the start", S(COMMUTE, { 3600, OFF | L }, COMMUTE, { 3600, OFF | L }), USB, true, false, 0, 0);
    CHECK(!locked_asks && trips == 2 && seen_pct() > 85, "asked %d, trips %d, seen %d %%", locked_asks, trips, seen_pct());
    drive("two minutes in the car before it is switched on", S({ 120, OFF }, { 20, ON }, { 600, DRIVE }, { 12, OFF }, { 3600, OFF | L }), USB, true, true, 0, 0);
    CHECK(!locked_asks && trips == 1 && seen_pct() > 90, "asked %d, trips %d, seen %d %%", locked_asks, trips, seen_pct());
    drive("the car silent for longer than it is asked", S(COMMUTE, { 1, PLUG }, { 90, ASLEEP }, COMMUTE, { 3600, OFF | L }), USB, true, true, 0, 0);
    CHECK(!locked_asks && trips == 2 && seen_pct() > 90, "asked %d, trips %d, seen %d %%", locked_asks, trips, seen_pct());
    drive("sniffer before the drive", S({ 200, ON }, { 600, DRIVE }, { 12, OFF }, { 3600, OFF | L }), USB, true, true, 60, 's');
    CHECK(!locked_asks && trips == 1 && seen_pct() > 90, "asked %d, trips %d, seen %d %%", locked_asks, trips, seen_pct());
    sniff_s = 700;                                           /* driven off and parked again before it ends */
    drive("sniffer while parked, over a short drive", S(COMMUTE, { 100, OFF }, { 20, ON }, { 60, DRIVE }, { 12, OFF }, { 3600, OFF | L }), USB, true, true, 1080, 's');
    CHECK(!locked_asks && trips == 1, "asked %d, trips %d", locked_asks, trips);
    sniff_s = 60;
    drive("sixteen minutes in a jam", S({ 20, ON }, { 300, DRIVE }, { 1000, LIGHT }, { 300, DRIVE }, { 12, OFF }, { 3600, OFF | L }), USB, false, true, 0, 0);
    CHECK(!locked_asks && seen_pct() > 95, "asked %d, seen %d %%", locked_asks, seen_pct());
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
