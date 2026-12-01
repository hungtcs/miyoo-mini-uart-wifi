#include "wifi_portal.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "sdkconfig.h"

static const char *TAG = "wifi_portal";
static const char *NVS_NS = "gw_cfg";

static bool s_ap_active = false;
static httpd_handle_t s_httpd = NULL;
static esp_netif_t *s_ap_netif = NULL;
static gw_config_t s_portal_cfg = {0};
static gw_status_cb_t s_status_cb = NULL;
static gw_apply_wifi_cb_t s_apply_cb = NULL;

bool wifi_portal_is_ap_active(void)
{
    return s_ap_active;
}

esp_err_t gw_config_load(gw_config_t *cfg)
{
    if (!cfg) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(cfg, 0, sizeof(*cfg));
    strncpy(cfg->ssid, CONFIG_GW_WIFI_SSID, sizeof(cfg->ssid) - 1);
    strncpy(cfg->password, CONFIG_GW_WIFI_PASSWORD, sizeof(cfg->password) - 1);
    cfg->baud_rate = CONFIG_GW_PPP_UART_BAUD;

    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return ESP_OK;
    }

    size_t len = sizeof(cfg->ssid);
    nvs_get_str(h, "ssid", cfg->ssid, &len);

    len = sizeof(cfg->password);
    nvs_get_str(h, "pass", cfg->password, &len);

    uint32_t baud = 0;
    if (nvs_get_u32(h, "baud", &baud) == ESP_OK && baud >= 9600 && baud <= 2000000) {
        cfg->baud_rate = baud;
    }

    nvs_close(h);
    return ESP_OK;
}

esp_err_t gw_config_save(const gw_config_t *cfg)
{
    if (!cfg) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    nvs_set_str(h, "ssid", cfg->ssid);
    nvs_set_str(h, "pass", cfg->password);
    nvs_set_u32(h, "baud", cfg->baud_rate);
    err = nvs_commit(h);
    nvs_close(h);
    return err;
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void url_decode(const char *src, char *dst, size_t dst_len)
{
    size_t i = 0;
    while (*src && i + 1 < dst_len) {
        if (*src == '+') {
            dst[i++] = ' ';
            src++;
        } else if (*src == '%' && src[1] && src[2]) {
            int hi = hex_val(src[1]);
            int lo = hex_val(src[2]);
            if (hi >= 0 && lo >= 0) {
                dst[i++] = (char)((hi << 4) | lo);
                src += 3;
            } else {
                dst[i++] = *src++;
            }
        } else {
            dst[i++] = *src++;
        }
    }
    dst[i] = '\0';
}

static bool form_get_field(const char *body, const char *key, char *out, size_t out_len)
{
    size_t klen = strlen(key);
    const char *p = body;
    while (p && *p) {
        if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
            const char *val = p + klen + 1;
            const char *amp = strchr(val, '&');
            size_t vlen = amp ? (size_t)(amp - val) : strlen(val);
            char tmp[192];
            if (vlen >= sizeof(tmp)) {
                vlen = sizeof(tmp) - 1;
            }
            memcpy(tmp, val, vlen);
            tmp[vlen] = '\0';
            url_decode(tmp, out, out_len);
            return true;
        }
        p = strchr(p, '&');
        if (p) p++;
    }
    return false;
}

static void reboot_task(void *arg)
{
    vTaskDelay(pdMS_TO_TICKS(1000));
    esp_restart();
}

static void sanitize_json_str(const char *in, char *out, size_t out_len)
{
    size_t j = 0;
    for (size_t i = 0; in[i] && j + 1 < out_len; i++) {
        char c = in[i];
        if (c == '"' || c == '\\' || (unsigned char)c < 0x20) {
            c = '_';
        }
        out[j++] = c;
    }
    out[j] = '\0';
}

static const char *INDEX_HTML_FMT =
    "<!DOCTYPE html><html><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>Miyoo Mini ESP32 WiFi</title>"
    "<style>"
    "body{font-family:sans-serif;max-width:420px;margin:20px auto;padding:0 16px;background:#111;color:#eee}"
    "h2{color:#4fc3f7}label{display:block;margin:12px 0 4px;font-size:14px}"
    "input,select,button{width:100%%;padding:10px;border-radius:6px;border:1px solid #333;background:#222;color:#fff;box-sizing:border-box;font-size:15px}"
    "button{margin-top:14px;background:#0288d1;border:none;font-weight:bold;cursor:pointer}"
    "button.sec{background:#37474f;margin-top:8px}"
    ".net{padding:8px;margin:6px 0;background:#1e1e1e;border:1px solid #333;border-radius:6px;cursor:pointer;display:flex;justify-content:space-between}"
    ".net:hover{border-color:#4fc3f7}"
    "</style></head><body>"
    "<h2>Miyoo Mini Wi-Fi Setup</h2>"
    "<button class='sec' onclick='scan()'>Scan 2.4GHz Wi-Fi</button>"
    "<div id='list'></div>"
    "<form method='POST' action='/save'>"
    "<label>Wi-Fi SSID (2.4GHz)</label>"
    "<input id='ssid' name='ssid' value='%s' required maxlength='32'>"
    "<label>Wi-Fi Password</label>"
    "<input name='pass' type='password' value='%s' maxlength='64'>"
    "<label>PPP UART Baud Rate</label>"
    "<select name='baud'>"
    "<option value='115200'%s>115200 bps (Safe)</option>"
    "<option value='460800'%s>460800 bps</option>"
    "<option value='921600'%s>921600 bps (Recommended)</option>"
    "<option value='1500000'%s>1500000 bps (Fast)</option>"
    "</select>"
    "<button type='submit'>Save &amp; Apply</button>"
    "</form>"
    "<script>"
    "async function scan(){"
    "const el=document.getElementById('list');el.innerHTML='Scanning...';"
    "try{const r=await fetch('/scan');const arr=await r.json();el.innerHTML='';"
    "arr.forEach(a=>{const d=document.createElement('div');d.className='net';"
    "d.innerHTML='<span>'+a.ssid+'</span><span>'+a.rssi+' dBm</span>';"
    "d.onclick=()=>{document.getElementById('ssid').value=a.ssid;};el.appendChild(d);});"
    "}catch(e){el.innerHTML='Scan failed';}}"
    "</script></body></html>";

static esp_err_t handle_index(httpd_req_t *req)
{
    char *html = malloc(2560);
    if (!html) {
        return httpd_resp_send_500(req);
    }
    snprintf(html, 2560, INDEX_HTML_FMT,
             s_portal_cfg.ssid,
             s_portal_cfg.password,
             s_portal_cfg.baud_rate == 115200 ? " selected" : "",
             s_portal_cfg.baud_rate == 460800 ? " selected" : "",
             s_portal_cfg.baud_rate == 921600 ? " selected" : "",
             s_portal_cfg.baud_rate == 1500000 ? " selected" : "");
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    esp_err_t ret = httpd_resp_send(req, html, HTTPD_RESP_USE_STRLEN);
    free(html);
    return ret;
}

static esp_err_t handle_status(httpd_req_t *req)
{
    bool wifi_up = false;
    char ip_buf[24] = "0.0.0.0";
    int rssi = 0;
    if (s_status_cb) {
        s_status_cb(&wifi_up, ip_buf, sizeof(ip_buf), &rssi);
    }
    char safe_ssid[33];
    sanitize_json_str(s_portal_cfg.ssid, safe_ssid, sizeof(safe_ssid));

    char json[256];
    snprintf(json, sizeof(json),
             "{\"ssid\":\"%s\",\"wifi_up\":%s,\"ip\":\"%s\",\"rssi\":%d,\"baud\":%lu,\"ap\":%s}",
             safe_ssid,
             wifi_up ? "true" : "false",
             ip_buf,
             rssi,
             (unsigned long)s_portal_cfg.baud_rate,
             s_ap_active ? "true" : "false");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
}

/* Plain-text scan endpoint for ultra-simple C parsing on Miyoo Mini: "RSSI\tAUTH\tSSID\n" */
static esp_err_t handle_scan_txt(httpd_req_t *req)
{
    wifi_scan_config_t scan_cfg = {.show_hidden = false};
    esp_err_t err = esp_wifi_scan_start(&scan_cfg, true);
    if (err != ESP_OK) {
        /* If STA is mid-connect, disconnect briefly and retry scan */
        esp_wifi_disconnect();
        vTaskDelay(pdMS_TO_TICKS(100));
        err = esp_wifi_scan_start(&scan_cfg, true);
    }

    uint16_t count = 16;
    wifi_ap_record_t records[16];
    memset(records, 0, sizeof(records));
    if (err == ESP_OK) {
        esp_wifi_scan_get_ap_records(&count, records);
    } else {
        count = 0;
    }

    char *out = malloc(1536);
    if (!out) {
        return httpd_resp_send_500(req);
    }
    size_t pos = 0;
    out[0] = '\0';
    for (uint16_t i = 0; i < count && pos + 64 < 1536; i++) {
        if (records[i].ssid[0] == '\0') {
            continue;
        }
        /* Deduplicate SSIDs */
        bool dup = false;
        for (uint16_t j = 0; j < i; j++) {
            if (strcmp((const char *)records[i].ssid, (const char *)records[j].ssid) == 0) {
                dup = true;
                break;
            }
        }
        if (dup) {
            continue;
        }
        const char *auth = (records[i].authmode == WIFI_AUTH_OPEN) ? "OPEN" : "PSK";
        pos += (size_t)snprintf(out + pos, 1536 - pos, "%d\t%s\t%s\n",
                                records[i].rssi, auth, (const char *)records[i].ssid);
    }

    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    esp_err_t ret = httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    free(out);
    return ret;
}

static esp_err_t handle_scan_json(httpd_req_t *req)
{
    wifi_scan_config_t scan_cfg = {.show_hidden = false};
    esp_err_t err = esp_wifi_scan_start(&scan_cfg, true);
    if (err != ESP_OK) {
        esp_wifi_disconnect();
        vTaskDelay(pdMS_TO_TICKS(100));
        err = esp_wifi_scan_start(&scan_cfg, true);
    }

    uint16_t count = 12;
    wifi_ap_record_t records[12];
    if (err == ESP_OK) {
        esp_wifi_scan_get_ap_records(&count, records);
    } else {
        count = 0;
    }

    char *json = malloc(1536);
    if (!json) {
        return httpd_resp_send_500(req);
    }
    size_t pos = 0;
    pos += (size_t)snprintf(json + pos, 1536 - pos, "[");
    for (uint16_t i = 0; i < count && pos + 80 < 1536; i++) {
        if (records[i].ssid[0] == '\0') {
            continue;
        }
        if (pos > 1) {
            json[pos++] = ',';
        }
        char safe_ssid[33];
        sanitize_json_str((const char *)records[i].ssid, safe_ssid, sizeof(safe_ssid));
        pos += (size_t)snprintf(json + pos, 1536 - pos,
                                "{\"ssid\":\"%s\",\"rssi\":%d}", safe_ssid, records[i].rssi);
    }
    snprintf(json + pos, 1536 - pos, "]");

    httpd_resp_set_type(req, "application/json");
    esp_err_t ret = httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
    free(json);
    return ret;
}

static esp_err_t handle_save(httpd_req_t *req)
{
    char body[384] = {0};
    int len = req->content_len;
    if (len <= 0 || len >= (int)sizeof(body)) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid body");
    }
    int recv_len = httpd_req_recv(req, body, len);
    if (recv_len <= 0) {
        return httpd_resp_send_500(req);
    }
    body[recv_len] = '\0';

    gw_config_t new_cfg = s_portal_cfg;
    form_get_field(body, "ssid", new_cfg.ssid, sizeof(new_cfg.ssid));
    form_get_field(body, "pass", new_cfg.password, sizeof(new_cfg.password));

    bool baud_changed = false;
    char baud_str[16] = {0};
    if (form_get_field(body, "baud", baud_str, sizeof(baud_str))) {
        uint32_t b = (uint32_t)strtoul(baud_str, NULL, 10);
        if (b >= 9600 && b <= 2000000 && b != new_cfg.baud_rate) {
            new_cfg.baud_rate = b;
            baud_changed = true;
        }
    }

    ESP_LOGI(TAG, "Saving config: SSID='%s', baud=%lu (changed=%d)",
             new_cfg.ssid, (unsigned long)new_cfg.baud_rate, baud_changed);
    gw_config_save(&new_cfg);
    s_portal_cfg = new_cfg;

    if (!s_ap_active && !baud_changed && s_apply_cb) {
        /* Hot-switch Wi-Fi without dropping PPP link! */
        httpd_resp_set_type(req, "text/plain; charset=utf-8");
        httpd_resp_sendstr(req, "OK:HOT_SWITCH\n");
        s_apply_cb(&new_cfg);
        return ESP_OK;
    }

    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_sendstr(req,
                       "<!DOCTYPE html><html><body style='background:#111;color:#eee;font-family:sans-serif;text-align:center;margin-top:40px'>"
                       "<h2>Saved!</h2><p>ESP32-C3 is rebooting...</p></body></html>");
    xTaskCreate(reboot_task, "reboot_task", 2048, NULL, 5, NULL);
    return ESP_OK;
}

esp_err_t wifi_portal_init_httpd(const gw_config_t *current_cfg,
                                 gw_status_cb_t status_cb,
                                 gw_apply_wifi_cb_t apply_cb)
{
    if (current_cfg) {
        s_portal_cfg = *current_cfg;
    }
    s_status_cb = status_cb;
    s_apply_cb = apply_cb;

    if (s_httpd) {
        return ESP_OK;
    }

    httpd_config_t http_cfg = HTTPD_DEFAULT_CONFIG();
    http_cfg.max_uri_handlers = 8;
    esp_err_t err = httpd_start(&s_httpd, &http_cfg);
    if (err == ESP_OK) {
        const httpd_uri_t uri_index = {.uri = "/", .method = HTTP_GET, .handler = handle_index};
        const httpd_uri_t uri_status = {.uri = "/status", .method = HTTP_GET, .handler = handle_status};
        const httpd_uri_t uri_scan = {.uri = "/scan", .method = HTTP_GET, .handler = handle_scan_json};
        const httpd_uri_t uri_scan_txt = {.uri = "/scan.txt", .method = HTTP_GET, .handler = handle_scan_txt};
        const httpd_uri_t uri_save = {.uri = "/save", .method = HTTP_POST, .handler = handle_save};
        httpd_register_uri_handler(s_httpd, &uri_index);
        httpd_register_uri_handler(s_httpd, &uri_status);
        httpd_register_uri_handler(s_httpd, &uri_scan);
        httpd_register_uri_handler(s_httpd, &uri_scan_txt);
        httpd_register_uri_handler(s_httpd, &uri_save);
        ESP_LOGI(TAG, "HTTP config API ready on port 80 (http://%s)", CONFIG_GW_PPP_SERVER_IP);
    }
    return err;
}

esp_err_t wifi_portal_start_ap(void)
{
    if (s_ap_active) {
        return ESP_OK;
    }
    s_ap_active = true;

    ESP_LOGI(TAG, "Starting AP Web Setup Portal: SSID='Miyoo-WiFi-Setup' @ http://192.168.4.1");

    if (!s_ap_netif) {
        s_ap_netif = esp_netif_create_default_wifi_ap();
    }

    esp_wifi_disconnect();
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));

    wifi_config_t ap_cfg = {
        .ap = {
            .ssid = "Miyoo-WiFi-Setup",
            .ssid_len = strlen("Miyoo-WiFi-Setup"),
            .channel = 6,
            .max_connection = 4,
            .authmode = WIFI_AUTH_OPEN,
        },
    };
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_cfg));
    esp_wifi_set_max_tx_power(34);
    return ESP_OK;
}
