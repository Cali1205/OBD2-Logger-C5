/* What influx.c needs of the HTTP client, for test_net.c. */
#pragma once
#include "idf.h"
typedef void *esp_http_client_handle_t;
typedef enum { HTTP_METHOD_GET, HTTP_METHOD_POST } esp_http_client_method_t;
typedef enum { HTTP_EVENT_ON_HEADER, HTTP_EVENT_ON_DATA } esp_http_client_event_id_t;
typedef struct {
    esp_http_client_event_id_t event_id;
    void *user_data, *data;
    int data_len;
    char *header_key, *header_value;
} esp_http_client_event_t;
typedef struct {
    const char *url;
    esp_http_client_method_t method;
    int timeout_ms;
    bool keep_alive_enable;
    esp_err_t (*event_handler)(esp_http_client_event_t *e);
    void *user_data;
    esp_err_t (*crt_bundle_attach)(void *conf);
} esp_http_client_config_t;
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c);
esp_err_t esp_http_client_set_header(esp_http_client_handle_t h, const char *k, const char *v);
esp_err_t esp_http_client_set_post_field(esp_http_client_handle_t h, const char *data, int len);
esp_err_t esp_http_client_set_url(esp_http_client_handle_t h, const char *url);
esp_err_t esp_http_client_set_method(esp_http_client_handle_t h, esp_http_client_method_t m);
esp_err_t esp_http_client_perform(esp_http_client_handle_t h);
int esp_http_client_get_status_code(esp_http_client_handle_t h);
esp_err_t esp_http_client_close(esp_http_client_handle_t h);
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t h);
