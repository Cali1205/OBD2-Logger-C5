/* The network task (net.c, influx.c, jolt_report.c) against a simulated phone, WLAN and Car2X. The point: while the
 * phone offers it, uploads and jolt reports go through it and the logger looks for no WLAN; without it everything
 * is as before; and whoever wants the net task gets it at once. */
#include <stdarg.h>
#include "idf.h"
typedef void *TaskHandle_t;
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(m) ((void)(m))
#define portEXIT_CRITICAL(m) ((void)(m))
void xTaskCreate(void (*fn)(void *), const char *name, int stack, void *arg, int prio, TaskHandle_t *h);
void xTaskNotifyGive(TaskHandle_t h);
void vTaskDelete(TaskHandle_t h);
const char *esp_err_to_name(esp_err_t e);
unsigned esp_get_minimum_free_heap_size(void);

#include "../../main/net.c"
#define TAG tag_influx
#include "../../main/influx.c"
#undef TAG
#define TAG tag_jolt
#include "../../main/jolt_report.c"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", scene, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---------------------------------------------------------------- the world */
enum { R_INFLUX = RELAY_INFLUX, R_JOLT = RELAY_JOLT, R_BOTH = 3 };
static const char *scene;
static cfg_t cfg;
static int64_t now, end_ms, fed_ms;
static bool notified, in_range, ip, radio_up, verbose;
/* the phone */
static int serves;                              /* what it offers */
static int influx_status, jolt_status, reply_ms;
static int asked_influx, asked_jolt, taken_influx, given_up, batches, waiting;
static int64_t asked_ms, last_jolt_ask, worst_jolt_gap, given_up_ms;
static char jolt_sent[400], influx_url[400];
/* the WLAN */
static int joins, posts, wifi_reports, offs;
static char trace[600], order[100];
/* once, at ev_ms: what comes in */
static int64_t ev_ms = -1;
static void (*ev)(void);
static void (*at_last)(void);                   /* once, when the last batch is out */

static void note(char c) { size_t n = strlen(order); if (n + 1 < sizeof order) order[n] = c; }

static void tick(int64_t ms)
{
    for (int64_t to = now + ms; now < to;) {
        now += to - now < 100 ? to - now : 100;
        if (now - fed_ms >= 5000) {                 /* a polling round: a point for jolt */
            fed_ms = now;
            sample_t x = { .dev_ms = now, .has_gps = true, .has_soc = true, .lat = 48, .lon = 9, .soc = 70 };
            net_report(&x, false);
        }
        if (ev && now >= ev_ms) { void (*f)(void) = ev; ev = NULL; f(); }
        if (now >= end_ms) net_stopping = true;
    }
}

int64_t dev_ms(void) { return now; }
void sim_log(const char *fmt, ...) { if (!verbose) return; va_list ap; va_start(ap, fmt); printf("%7.1f ", now / 1000.0); vprintf(fmt, ap); puts(""); va_end(ap); }
void xTaskCreate(void (*fn)(void *), const char *name, int stack, void *arg, int prio, TaskHandle_t *h) { (void)fn; (void)name; (void)stack; (void)arg; (void)prio; *h = (TaskHandle_t)1; }
void xTaskNotifyGive(TaskHandle_t h) { (void)h; notified = true; }
void vTaskDelete(TaskHandle_t h) { (void)h; }
int ulTaskNotifyTake(int clear, int64_t ms)
{
    (void)clear;
    for (int64_t to = now + ms; now < to && !notified && !net_stopping;) tick(to - now < 100 ? to - now : 100);
    if (!ms) tick(1);                               /* a task that spins still ends */
    notified = false;
    return 0;
}
void vTaskDelay(int64_t ms) { tick(ms); }
const char *esp_err_to_name(esp_err_t e) { (void)e; return "?"; }
unsigned esp_get_minimum_free_heap_size(void) { return 0; }
bool ble_reboot_pending(void) { return false; }
void ble_say(const char *fmt, ...) { (void)fmt; }

int ble_relay(void) { return serves; }
/* as ble_tx.c does it: go() and the relay looked at every 100 ms, the answer after reply_ms */
bool ble_up(int server, const char *url, const char *body, size_t len, bool (*go)(void), int *status, char *answer, size_t cap)
{
    if (!go() || !(serves & server)) return false;
    if (server == R_JOLT) {
        if (last_jolt_ask && now - last_jolt_ask > worst_jolt_gap) worst_jolt_gap = now - last_jolt_ask;
        last_jolt_ask = now; asked_jolt++;
        snprintf(jolt_sent, sizeof jolt_sent, "%.*s", (int)len, body);
    } else {
        asked_influx++; asked_ms = now; note('p');
        snprintf(influx_url, sizeof influx_url, "%s", url);
    }
    for (int64_t t0 = now; now - t0 < reply_ms;) {
        tick(100);
        if (!go() || !(serves & server)) { if (!given_up++) given_up_ms = now; return false; }
    }
    *status = server == R_JOLT ? jolt_status : influx_status;
    snprintf(answer, cap, "%s", "");
    if (server == R_INFLUX && *status == 204) taken_influx++;
    return true;
}

void net_wifi_init(void) {}
void wifi_off(void) { if (radio_up) offs++; radio_up = ip = false; }
bool wifi_is_up(void) { return radio_up; }
bool wifi_has_ip(void) { return ip; }
const char *wifi_ssid_now(void) { return ""; }
void scan_report(void) { note('s'); }
void wifi_keepalive(void) {}
bool connect_known(bool road)
{
    if (ip) return true;
    joins++; note('w');
    size_t n = strlen(trace);
    snprintf(trace + n, sizeof trace - n, "%lld%s ", (long long)(now / 1000), road ? "r" : "");
    tick(2000);
    radio_up = true; ip = in_range;
    return ip;
}

/* the storage: `batches` wait after every rotation */
void storage_rotate(void) { waiting = batches; }
bool storage_upload(const cfg_t *c, post_fn post, void *ctx)
{
    (void)c;
    for (; waiting; waiting--) if (!post("signals,vehicle=x soc_raw=1 1\n", 30, ctx)) return false;
    if (at_last) { at_last(); at_last = NULL; }
    return true;
}
bool storage_pending(void) { return waiting; }
bool storage_append(const char *line) { (void)line; return true; }
void storage_add_sync(uint32_t epoch, int64_t dev, int64_t utc) { (void)epoch; (void)dev; (void)utc; }

static esp_http_client_config_t http;
static bool http_report;
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c) { http = *c; http_report = strstr(c->url, "/api/live/report"); return &http; }
esp_err_t esp_http_client_perform(esp_http_client_handle_t h)
{
    (void)h;
    if (http_report) wifi_reports++; else posts++;
    esp_http_client_event_t e = { .event_id = HTTP_EVENT_ON_HEADER, .user_data = http.user_data, .header_key = "Date",
                                  .header_value = "Sat, 26 Dec 2026 12:00:00 GMT" };
    http.event_handler(&e);
    return ESP_OK;
}
int esp_http_client_get_status_code(esp_http_client_handle_t h) { (void)h; return http_report ? 200 : 204; }
esp_err_t esp_http_client_set_header(esp_http_client_handle_t h, const char *k, const char *v) { (void)h; (void)k; (void)v; return ESP_OK; }
esp_err_t esp_http_client_set_post_field(esp_http_client_handle_t h, const char *d, int n) { (void)h; (void)d; (void)n; return ESP_OK; }
esp_err_t esp_http_client_set_url(esp_http_client_handle_t h, const char *url) { (void)h; (void)url; return ESP_OK; }
esp_err_t esp_http_client_set_method(esp_http_client_handle_t h, esp_http_client_method_t m) { (void)h; (void)m; return ESP_OK; }
esp_err_t esp_http_client_close(esp_http_client_handle_t h) { (void)h; return ESP_OK; }
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t h) { (void)h; return ESP_OK; }
esp_err_t esp_crt_bundle_attach(void *conf) { (void)conf; return ESP_OK; }

/* ---------------------------------------------------------------- scenes */
static void fresh(const char *name, int phone)
{
    scene = name;
    cfg_defaults(&cfg);
    cfg_set(&cfg, "wifi1_ssid", "example"); cfg_set(&cfg, "influx_url", "https://influx.example.org");
    cfg_set(&cfg, "influx_db", "car"); cfg_set(&cfg, "jolt_url", "https://jolt.example.org");
    now = fed_ms = 0; notified = false; net_stopping = net_held = busy = road_req = false;
    req_gen = done_gen = scan_gen = scan_done = 0;
    net_last_ok_ms = net_last_report_ms = -1; upload_err[0] = 0; taken = 0; last_sync_dev = -1; tried_ms = 0; jolt_refused = false;
    rep = (report_t){ 0 };
    in_range = true; ip = radio_up = false;
    serves = phone; influx_status = 204; jolt_status = 200; reply_ms = 200; batches = 1; waiting = 0;
    asked_influx = asked_jolt = taken_influx = given_up = joins = posts = wifi_reports = offs = 0;
    asked_ms = last_jolt_ask = worst_jolt_gap = given_up_ms = 0; jolt_sent[0] = influx_url[0] = trace[0] = 0;
    memset(order, 0, sizeof order);
    ev = at_last = NULL;
    net_start(&cfg, 1);
}

static void run(int seconds) { end_ms = now + seconds * 1000LL; net_stopping = false; net_task(NULL); task = (TaskHandle_t)1; }
static void at(int64_t ms, void (*f)(void)) { ev_ms = ms; ev = f; }

static void ev_stop(void) { net_stopping = true; }
static void ev_request(void) { net_flush(0); }
static void ev_road(void) { net_flush_road(); }
static void ev_scan(void) { scan_gen++; notified = true; }           /* net_scan() without its waiting */
static void ev_hold(void) { net_release(); }
static void ev_unhold(void) { net_hold(false); }
static void ev_gone(void) { serves = 0; }
static void ev_relay(void) { serves = R_JOLT; }                      /* nothing wakes the task for it */

static void test_held(void)
{
    fresh("held, phone", R_BOTH);
    cfg_set(&cfg, "jolt_token", "example");               /* the logger's own: must not show up */
    net_hold(true);
    run(600);
    CHECK(asked_influx >= 9 && taken_influx == asked_influx, "uploads through the phone: %d, taken %d", asked_influx, taken_influx);
    CHECK(!joins && !posts && !wifi_reports, "no WLAN while held: %d joins, %d posts, %d reports", joins, posts, wifi_reports);
    CHECK(net_batches() == (uint32_t)taken_influx && net_last_ok_ms > 500000 && !upload_err[0], "upload counted: %u %lld '%s'", (unsigned)net_batches(), (long long)net_last_ok_ms, upload_err);
    CHECK(!strcmp(influx_url, "https://influx.example.org/api/v3/write_lp?db=car&precision=millisecond&no_sync=true"), "url %s", influx_url);
    CHECK(asked_jolt >= 35 && worst_jolt_gap <= 17000, "jolt every %d s while held: %d reports, gap %lld ms", cfg.jolt_every_s, asked_jolt, (long long)worst_jolt_gap);
    CHECK(strstr(jolt_sent, "\"token\":\"\"") && net_last_report_ms > 500000, "jolt body %s", jolt_sent);

    fresh("held, no phone", 0);
    cfg_set(&cfg, "jolt_token", "example");
    net_hold(true);
    run(600);
    CHECK(!asked_influx && !asked_jolt && !joins && !posts && !wifi_reports, "nothing at all: %d %d %d %d %d", asked_influx, asked_jolt, joins, posts, wifi_reports);

    fresh("held, phone fails", R_INFLUX);
    influx_status = 500;
    net_hold(true);
    run(200);
    CHECK(asked_influx == 3 && !joins && !net_batches() && net_last_ok_ms < 0 && !strcmp(upload_err, "HTTP 500"), "%d tries, %d joins, '%s'", asked_influx, joins, upload_err);
}

static void test_timer(void)
{
    fresh("timer, phone", R_BOTH);
    cfg_set(&cfg, "jolt_token", "example");
    run(300);
    CHECK(asked_influx == 4 && !joins && !posts && !wifi_reports, "the phone instead of the WLAN: %d, %d joins", asked_influx, joins);

    fresh("timer, phone fails", R_INFLUX);
    influx_status = 500; in_range = false;
    run(200);
    CHECK(!strcmp(order, "pwpwpw"), "the phone first, then the WLAN: %s", order);
    CHECK(!strcmp(upload_err, "HTTP 500"), "why: %s", upload_err);

    fresh("timer, jolt only", R_JOLT);
    run(200);
    CHECK(!asked_influx && joins == 1 && posts > 0 && asked_jolt > 5, "influx over the WLAN: %d joins, %d posts, %d reports by phone", joins, posts, asked_jolt);

    fresh("timer, phone without jolt", R_INFLUX);       /* the logger's own token: jolt still needs the WLAN */
    cfg_set(&cfg, "jolt_token", "example");
    run(300);
    CHECK(asked_influx >= 1 && joins == 1 && wifi_reports > 5 && !asked_jolt, "%d joins, %d reports over WLAN", joins, wifi_reports);

    fresh("jolt 401 by phone", R_BOTH);
    cfg_set(&cfg, "jolt_token", "example");
    jolt_status = 401;
    run(100);
    CHECK(asked_jolt > 0 && jolt_on() && net_last_report_ms < 0, "the app's token, not ours: %d", asked_jolt);

    fresh("relay comes late", 0);
    cfg_set(&cfg, "upload_every_s", "3600");
    at(20000, ev_relay);
    run(100);
    CHECK(asked_jolt >= 4, "jolt by phone does not wait for the upload timer: %d", asked_jolt);

    fresh("request", R_BOTH);
    at(30000, ev_request);
    run(45);
    CHECK(joins == 1 && posts > 0 && !asked_influx, "asked for: the WLAN, not the phone (%d joins, %d phone)", joins, asked_influx);

    fresh("long backlog", R_BOTH);
    batches = 200; reply_ms = 1000;
    run(300);
    CHECK(taken_influx == 200 && worst_jolt_gap <= 18000, "jolt goes on: %d batches, gap %lld ms", taken_influx, (long long)worst_jolt_gap);
}

/* a phone upload that waits 15 s for its answer, started at 60 s; at 65 s something comes in. One that goes on
 * after that is cut once more by the end of the run. */
static void test_abort(void)
{
    static const struct { const char *name; void (*ev)(void); bool held; const char *after; int cuts; } A[] = {
        { "stop",            ev_stop,    false, "p", 1 },
        { "request",         ev_request, false, "pw", 1 },
        { "scan",            ev_scan,    false, "psp", 2 },
        { "hold",            ev_hold,    false, "pp", 2 },     /* goes on, from the held side */
        { "gone",            ev_gone,    false, "pw", 1 },     /* the phone failed: the WLAN, as before */
        { "request, held",   ev_request, true,  "pp", 2 },
        { "unhold",          ev_unhold,  true,  "p", 1 },
        { "scan, held",      ev_scan,    true,  "pp", 2 },
        { "gone, held",      ev_gone,    true,  "p", 1 },
    };
    for (size_t i = 0; i < sizeof A / sizeof A[0]; i++) {
        fresh(A[i].name, R_INFLUX);
        reply_ms = 15000; in_range = false;
        if (A[i].held) net_hold(true);
        at(65000, A[i].ev);
        run(70);
        CHECK(given_up == A[i].cuts && given_up_ms >= 65000 && given_up_ms - 65000 <= 100, "given up %d times, after %lld ms", given_up, (long long)(given_up_ms - 65000));
        CHECK(!strcmp(order, A[i].after), "then: %s, expected %s", order, A[i].after);
        CHECK(!upload_err[0] && !net_batches() && !busy, "no error, nothing counted, never busy: '%s' %u", upload_err, (unsigned)net_batches());
    }
    fresh("hold at the last batch", R_INFLUX);              /* Car2X has the radio: jolt gets no WLAN any more */
    cfg_set(&cfg, "jolt_token", "example");
    at_last = ev_hold;
    run(100);
    CHECK(taken_influx && !joins && !radio_up, "no WLAN after the hold: %d joins", joins);
    fresh("hold with the WLAN up", R_INFLUX);
    reply_ms = 15000; ip = radio_up = true;
    at(65000, ev_hold);
    run(66);
    CHECK(offs == 1 && !radio_up, "the radio is free at once: %d", offs);
}

/* the attempts over the WLAN without a phone, as they were before there was one */
static void test_no_phone(void)
{
    fresh("no phone", 0);
    in_range = false;
    run(150);                                   /* by the timer */
    at(150000, ev_request); run(20);
    at(200000, ev_road); run(50);
    net_release(); run(300);                    /* Car2X: nothing */
    at(520000, ev_unhold); run(170);
    CHECK(!strcmp(trace, "60 122 150 200r 580 642 "), "attempts at: %s", trace);
    CHECK(!asked_influx && !asked_jolt, "no phone, nothing to it");
}

int main(int argc, char **argv)     /* any argument: with the log */
{
    (void)argv;
    verbose = argc > 1;
    test_held();
    test_timer();
    test_abort();
    test_no_phone();
    printf("net: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
