#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char ssid[33];
    char password[65];
    uint32_t baud_rate;
} gw_config_t;

typedef void (*gw_status_cb_t)(bool *wifi_up, char *ip_buf, size_t ip_buf_len, int *rssi);
typedef void (*gw_apply_wifi_cb_t)(const gw_config_t *new_cfg);

esp_err_t gw_config_load(gw_config_t *cfg);
esp_err_t gw_config_save(const gw_config_t *cfg);

/* Start HTTP API server (always-on for Miyoo Mini via http://192.168.77.1:80) */
esp_err_t wifi_portal_init_httpd(const gw_config_t *current_cfg,
                                 gw_status_cb_t status_cb,
                                 gw_apply_wifi_cb_t apply_cb);

/* Also enable SoftAP "Miyoo-WiFi-Setup" (192.168.4.1) for phone fallback setup */
esp_err_t wifi_portal_start_ap(void);
bool wifi_portal_is_ap_active(void);

#ifdef __cplusplus
}
#endif
