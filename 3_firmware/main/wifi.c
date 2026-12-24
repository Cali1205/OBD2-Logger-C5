/* WLAN: whichever known network is in range, the scan for the app, the hotspot keepalive. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "net_priv.h"

static const char *TAG = "net";
#define BIT_IP BIT0
#define BIT_DOWN BIT1

static EventGroupHandle_t eg;
static volatile bool wifi_up;
/* With Car2X on, WLAN only gets short windows while the car stands: look briefly, then give the radio back */
static int join_ms(void) { return net_cfg && net_cfg->car2x ? 8000 : 15000; }
static int last_ap_ms(void) { return net_cfg && net_cfg->car2x ? 4000 : 6000; }
static char cur_ssid[33];
static volatile uint8_t last_reason;          /* why the last connection dropped or failed */
static char problem[80];                       /* the last failed attempt, for the app; empty after a success */

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        last_reason = ((wifi_event_sta_disconnected_t *)data)->reason;
        xEventGroupClearBits(eg, BIT_IP); xEventGroupSetBits(eg, BIT_DOWN);
    }
    else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) { xEventGroupClearBits(eg, BIT_DOWN); xEventGroupSetBits(eg, BIT_IP); }
}

void wifi_off(void)
{
    if (wifi_up) { esp_wifi_disconnect(); esp_wifi_stop(); wifi_up = false; }
    cur_ssid[0] = 0;
    xEventGroupClearBits(eg, BIT_IP);
}

/* every network in sight on the band given (NULL: both bands); the caller frees the list */
static wifi_ap_record_t *scan(uint16_t *n, const wifi_scan_config_t *sc)
{
    *n = 0;
    if (!wifi_up) { if (esp_wifi_start() != ESP_OK) return NULL; wifi_up = true; }
    int64_t t0 = dev_ms();
    if (esp_wifi_scan_start(sc, true) != ESP_OK || esp_wifi_scan_get_ap_num(n) != ESP_OK || !*n) { *n = 0; return NULL; }
    ESP_LOGI(TAG, "scan: %u networks in %lld ms", (unsigned)*n, (long long)(dev_ms() - t0));
    wifi_ap_record_t *recs = calloc(*n, sizeof *recs);
    if (!recs) { esp_wifi_clear_ap_list(); *n = 0; return NULL; }
    if (esp_wifi_scan_get_ap_records(n, recs) != ESP_OK) *n = 0;
    return recs;
}

static const char *auth_name(wifi_auth_mode_t a)
{
    switch (a) {
    case WIFI_AUTH_OPEN: return "open";
    case WIFI_AUTH_WEP: return "wep";
    case WIFI_AUTH_WPA3_PSK: return "wpa3";
    case WIFI_AUTH_WPA2_WPA3_PSK: return "wpa2/3";
    case WIFI_AUTH_WPA2_ENTERPRISE: case WIFI_AUTH_WPA3_ENTERPRISE: case WIFI_AUTH_WPA2_WPA3_ENTERPRISE: return "enterprise";
    default: return "wpa2";
    }
}

static const char *reason_text(uint8_t r)
{
    switch (r) {
    case 0: return "no IP address from the network";
    case WIFI_REASON_AUTH_EXPIRE: case WIFI_REASON_MIC_FAILURE: case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_AUTH_FAIL: case WIFI_REASON_HANDSHAKE_TIMEOUT: return "password wrong?";
    case WIFI_REASON_NO_AP_FOUND: return "not found";
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY: case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD: return "security type not supported";
    case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD: return "signal too weak";
    default: return "refused";
    }
}

/* the app asked which networks the logger sees: "wifi <rssi> <channel> <security> <ssid>" each, then "wifi-end <count>" */
void scan_report(void)
{
    uint16_t n;
    wifi_ap_record_t *recs = scan(&n, NULL);
    unsigned shown = 0;
    for (uint16_t i = 0; i < n; i++) {
        const char *ssid = (const char *)recs[i].ssid;
        bool ok = ssid[0];
        for (const char *c = ssid; *c; c++) if ((unsigned char)*c < 0x20) ok = false;   /* one line each */
        if (!ok) continue;
        ble_say("wifi %d %u %s %s", recs[i].rssi, recs[i].primary, auth_name(recs[i].authmode), ssid);
        shown++;
    }
    free(recs);
    ble_say("wifi-end %u", shown);
    if (!wifi_has_ip()) wifi_off();
}

/* the access point of the last connection: tried first, without a scan (a scan of both bands takes up to 20 s) */
static int last_pick = -1;
static uint8_t last_bssid[6], last_chan;

static bool join(int pick, const uint8_t *bssid, uint8_t chan, int wait_ms)
{
    if (!wifi_up) { if (esp_wifi_start() != ESP_OK) return false; wifi_up = true; }
    wifi_config_t wc = { 0 };
    strlcpy((char *)wc.sta.ssid, net_cfg->wifi_ssid[pick], sizeof wc.sta.ssid);
    strlcpy((char *)wc.sta.password, net_cfg->wifi_pass[pick], sizeof wc.sta.password);
    /* that access point: left to itself the driver takes the first one with the name, in a mesh often the weakest */
    wc.sta.bssid_set = true; memcpy(wc.sta.bssid, bssid, 6); wc.sta.channel = chan;
    esp_wifi_set_config(WIFI_IF_STA, &wc);
    xEventGroupClearBits(eg, BIT_DOWN);
    last_reason = 0;
    if (esp_wifi_connect() != ESP_OK) return false;
    EventBits_t b = xEventGroupWaitBits(eg, BIT_IP | BIT_DOWN, pdFALSE, pdFALSE, pdMS_TO_TICKS(wait_ms));
    if (!(b & BIT_IP)) { esp_wifi_disconnect(); return false; }
    problem[0] = 0;
    strlcpy(cur_ssid, net_cfg->wifi_ssid[pick], sizeof cur_ssid);
    last_pick = pick; memcpy(last_bssid, bssid, 6); last_chan = chan;
    return true;
}

bool connect_known(bool road)
{
    if (xEventGroupGetBits(eg) & BIT_IP) return true;
    if (last_pick >= 0 && net_cfg->wifi_ssid[last_pick][0]) {
        int64_t t0 = dev_ms();
        if (join(last_pick, last_bssid, last_chan, last_ap_ms())) {
            ESP_LOGI(TAG, "back on %s without a scan (%lld ms)", cur_ssid, (long long)(dev_ms() - t0));
            return true;
        }
    }
    /* 2.4 GHz first (about 2 s); the 5 GHz band, mostly passive and about 20 s, only if no known network is there */
    static const wifi_scan_config_t band[] = {
        { .channel_bitmap = { .ghz_2_channels = 0x7FFE, .ghz_5_channels = 1 } },
        { .channel_bitmap = { .ghz_2_channels = 1, .ghz_5_channels = 0x1FFFFFFE } },
    };
    uint16_t n = 0, seen = 0;
    int pick = -1, best = -1000;
    uint8_t bssid[6]; uint8_t chan = 0;
    for (int b = 0; b < (road ? 1 : 2) && pick < 0; b++) {   /* on the road: no 20 s for a hotspot on 5 GHz */
        wifi_ap_record_t *recs = scan(&n, &band[b]);
        if (!wifi_up) return false;
        seen += n;
        for (int r = 0; r < n; r++) {
            for (int k = 0; k < CFG_WIFI_MAX; k++) {
                if (net_cfg->wifi_ssid[k][0] && !strcmp((const char *)recs[r].ssid, net_cfg->wifi_ssid[k]) && recs[r].rssi > best) {
                    best = recs[r].rssi; pick = k; memcpy(bssid, recs[r].bssid, 6); chan = recs[r].primary;
                }
            }
        }
        free(recs);
    }
    n = seen;
    if (pick < 0) {
        snprintf(problem, sizeof problem, "none of the known WiFis in sight (%u networks seen)", (unsigned)n);
        ESP_LOGW(TAG, "%s", problem);
        wifi_off(); return false;
    }
    if (!join(pick, bssid, chan, join_ms())) {
        ESP_LOGW(TAG, "%s in range, but no connection (reason %u)", net_cfg->wifi_ssid[pick], last_reason);
        snprintf(problem, sizeof problem, "%s: %s", net_cfg->wifi_ssid[pick], reason_text(last_reason));
        wifi_off(); return false;
    }
    ESP_LOGI(TAG, "connected to %s (channel %u, %d dBm)", net_cfg->wifi_ssid[pick], chan, best);
    return true;
}

/* An iPhone hotspot lets a silent client go after about a minute (seen on the bench): one empty UDP
 * packet to the gateway every 15 s keeps it in. */
void wifi_keepalive(void)
{
    static int64_t last;
    if (!wifi_has_ip() || dev_ms() - last < KEEPALIVE_MS) return;
    last = dev_ms();
    esp_netif_ip_info_t ip;
    esp_netif_t *nif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (!nif || esp_netif_get_ip_info(nif, &ip) != ESP_OK || !ip.gw.addr) return;
    int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s < 0) return;
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(9), .sin_addr.s_addr = ip.gw.addr };   /* "discard" */
    sendto(s, "", 0, 0, (struct sockaddr *)&to, sizeof to);
    close(s);
}

void net_wifi_init(void)
{
    eg = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t wic = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wic));
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_STA);
#if CONFIG_SOC_WIFI_SUPPORT_5G
    esp_wifi_set_band_mode(WIFI_BAND_MODE_AUTO);          /* phone hotspots often send on 5 GHz only */
#endif
}

bool wifi_is_up(void) { return wifi_up; }

bool wifi_has_ip(void) { return eg && (xEventGroupGetBits(eg) & BIT_IP); }

const char *wifi_ssid_now(void) { return wifi_has_ip() ? cur_ssid : ""; }

const char *net_problem(void) { return problem; }
