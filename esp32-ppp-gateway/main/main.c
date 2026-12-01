#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "board_pins.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_ppp.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/lwip_napt.h"
#include "lwip/prot/ip.h"
#include "lwip/tcpip.h"
#include "nvs_flash.h"
#include "oled_ssd1306.h"
#include "sdkconfig.h"
#include "wifi_portal.h"

static const char *TAG = "ppp_gw";
static gw_config_t s_cfg = {0};

/* ---------- Runtime state ---------- */
typedef struct {
    esp_netif_driver_base_t base;
    uart_port_t uart_port;
} ppp_uart_driver_t;

static esp_netif_t *s_sta_netif = NULL;
static esp_netif_t *s_ppp_netif = NULL;
static ppp_uart_driver_t s_uart_driver = {
    .uart_port = BOARD_PPP_UART_PORT,
};
static SemaphoreHandle_t s_ppp_restart_sem = NULL;
static oled_handle_t s_oled = NULL;

static atomic_bool s_wifi_up = false;
static atomic_bool s_ppp_up = false;
static atomic_bool s_napt_on = false;
static atomic_uint_fast32_t s_tx_bytes = 0;
static atomic_uint_fast32_t s_rx_bytes = 0;

static esp_ip4_addr_t s_sta_ip = {0};
static esp_ip4_addr_t s_sta_dns = {0};

static inline void led_set(bool on)
{
    gpio_set_level(BOARD_LED_GPIO, on ? BOARD_LED_ACTIVE_LEVEL : !BOARD_LED_ACTIVE_LEVEL);
}

/* ---------- UART <-> esp_netif PPPoS driver ---------- */
static esp_err_t ppp_uart_transmit(void *h, void *buffer, size_t len)
{
    ppp_uart_driver_t *drv = (ppp_uart_driver_t *)h;
    int written = uart_write_bytes(drv->uart_port, (const char *)buffer, len);
    if (written > 0) {
        atomic_fetch_add(&s_tx_bytes, (uint32_t)written);
        return ESP_OK;
    }
    return ESP_FAIL;
}

static esp_err_t ppp_uart_post_attach(esp_netif_t *esp_netif, void *args)
{
    ppp_uart_driver_t *drv = (ppp_uart_driver_t *)args;
    drv->base.netif = esp_netif;

    const esp_netif_driver_ifconfig_t driver_ifconfig = {
        .driver_free_rx_buffer = NULL,
        .transmit = ppp_uart_transmit,
        .handle = drv,
    };
    return esp_netif_set_driver_config(esp_netif, &driver_ifconfig);
}

static void ppp_uart_rx_task(void *arg)
{
    uint8_t *buf = malloc(1024);
    if (!buf) {
        ESP_LOGE(TAG, "Failed to alloc UART RX buffer");
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "UART%d RX task started (TX=GPIO%d RX=GPIO%d @ %lu bps)",
             BOARD_PPP_UART_PORT, CONFIG_GW_PPP_TX_GPIO, CONFIG_GW_PPP_RX_GPIO,
             (unsigned long)s_cfg.baud_rate);

    while (true) {
        int len = uart_read_bytes(BOARD_PPP_UART_PORT, buf, 1024, pdMS_TO_TICKS(50));
        if (len > 0 && s_ppp_netif) {
            atomic_fetch_add(&s_rx_bytes, (uint32_t)len);
            esp_netif_receive(s_ppp_netif, buf, (size_t)len, NULL);
        }
    }
}

static void configure_ppp_server_params(void)
{
    esp_netif_ppp_config_t ppp_cfg = {
        .ppp_phase_event_enabled = true,
        .ppp_error_event_enabled = true,
#ifdef CONFIG_LWIP_ENABLE_LCP_ECHO
        .ppp_lcp_echo_disabled = false,
#endif
#ifdef CONFIG_LWIP_PPP_SERVER_SUPPORT
        .ppp_passive = true, /* Stay silent on UART until Miyoo Mini pppd initiates */
#endif
    };

#ifdef CONFIG_LWIP_PPP_SERVER_SUPPORT
    esp_netif_str_to_ip4(CONFIG_GW_PPP_SERVER_IP, &ppp_cfg.ppp_our_ip4_addr);
    esp_netif_str_to_ip4(CONFIG_GW_PPP_CLIENT_IP, &ppp_cfg.ppp_their_ip4_addr);

    if (s_sta_dns.addr != 0) {
        ppp_cfg.ppp_dns1_addr = s_sta_dns;
    } else {
        esp_netif_str_to_ip4(CONFIG_GW_PPP_FALLBACK_DNS, &ppp_cfg.ppp_dns1_addr);
    }
    esp_netif_str_to_ip4(CONFIG_GW_PPP_FALLBACK_DNS, &ppp_cfg.ppp_dns2_addr);
#endif

    ESP_ERROR_CHECK(esp_netif_ppp_set_params(s_ppp_netif, &ppp_cfg));
}

static void start_ppp_listen(void)
{
    configure_ppp_server_params();
    esp_netif_action_start(s_ppp_netif, NULL, 0, NULL);
    esp_netif_action_connected(s_ppp_netif, NULL, 0, NULL);
    ESP_LOGI(TAG, "PPPoS server listening passively (%s <-> %s)",
             CONFIG_GW_PPP_SERVER_IP, CONFIG_GW_PPP_CLIENT_IP);
}

static void ppp_restart_task(void *arg)
{
    while (true) {
        if (xSemaphoreTake(s_ppp_restart_sem, portMAX_DELAY) == pdTRUE) {
            vTaskDelay(pdMS_TO_TICKS(300));
            ESP_LOGI(TAG, "Re-arming PPPoS server listener...");
            esp_netif_action_disconnected(s_ppp_netif, NULL, 0, NULL);
            esp_netif_action_stop(s_ppp_netif, NULL, 0, NULL);
            vTaskDelay(pdMS_TO_TICKS(100));
            uart_flush_input(BOARD_PPP_UART_PORT);
            start_ppp_listen();
        }
    }
}

/* ---------- Event handlers ---------- */
static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (id == WIFI_EVENT_STA_START) {
        /* 8.5 dBm (34 * 0.25 dBm): known sweet spot for compact ceramic-antenna ESP32-C3 OLED boards */
        esp_wifi_set_max_tx_power(34);
        if (!wifi_portal_is_ap_active()) {
            ESP_LOGI(TAG, "Connecting to Wi-Fi SSID: %s (TX power=8.5dBm)", s_cfg.ssid);
            esp_wifi_connect();
        }
    } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *disc = (wifi_event_sta_disconnected_t *)data;
        atomic_store(&s_wifi_up, false);
        s_sta_ip.addr = 0;
        if (!wifi_portal_is_ap_active()) {
            ESP_LOGW(TAG, "Wi-Fi disconnected (reason=%d), retrying...", disc ? disc->reason : -1);
            esp_wifi_connect();
        }
    }
}

static void get_gw_status(bool *wifi_up, char *ip_buf, size_t ip_buf_len, int *rssi)
{
    bool up = atomic_load(&s_wifi_up);
    if (wifi_up) *wifi_up = up;
    if (ip_buf && ip_buf_len > 0) {
        if (up && s_sta_ip.addr != 0) {
            snprintf(ip_buf, ip_buf_len, IPSTR, IP2STR(&s_sta_ip));
        } else {
            snprintf(ip_buf, ip_buf_len, "0.0.0.0");
        }
    }
    if (rssi) {
        wifi_ap_record_t ap = {0};
        *rssi = (up && esp_wifi_sta_get_ap_info(&ap) == ESP_OK) ? ap.rssi : 0;
    }
}

static void apply_wifi_config(const gw_config_t *new_cfg)
{
    if (!new_cfg) return;
    s_cfg = *new_cfg;
    ESP_LOGI(TAG, "Hot-switching Wi-Fi STA to SSID: %s", s_cfg.ssid);

    wifi_config_t wifi_cfg = {0};
    strncpy((char *)wifi_cfg.sta.ssid, s_cfg.ssid, sizeof(wifi_cfg.sta.ssid) - 1);
    strncpy((char *)wifi_cfg.sta.password, s_cfg.password, sizeof(wifi_cfg.sta.password) - 1);
    wifi_cfg.sta.threshold.authmode = (s_cfg.password[0] == '\0') ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
    wifi_cfg.sta.pmf_cfg.capable = false;
    wifi_cfg.sta.pmf_cfg.required = false;

    esp_wifi_disconnect();
    esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg);
    esp_wifi_connect();
}

static void setup_napt_portmaps(void)
{
#if IP_NAPT && IP_NAPT_PORTMAP
    if (!atomic_load(&s_napt_on) || s_sta_ip.addr == 0) {
        return;
    }
    esp_ip4_addr_t peer_ip = {0};
    esp_netif_str_to_ip4(CONFIG_GW_PPP_CLIENT_IP, &peer_ip);

    LOCK_TCPIP_CORE();
    ip_portmap_add(IP_PROTO_TCP, s_sta_ip.addr, 8080, peer_ip.addr, 80);   /* HTTP file server */
    ip_portmap_add(IP_PROTO_TCP, s_sta_ip.addr, 2222, peer_ip.addr, 22);   /* SSH */
    ip_portmap_add(IP_PROTO_TCP, s_sta_ip.addr, 2323, peer_ip.addr, 23);   /* Telnet */
    UNLOCK_TCPIP_CORE();

    ESP_LOGI(TAG, "NAPT portmap active: " IPSTR ":8080->:80, :2222->:22, :2323->:23",
             IP2STR(&s_sta_ip));
#endif
}

static void on_ip_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)data;
        s_sta_ip = event->ip_info.ip;
        atomic_store(&s_wifi_up, true);

        esp_netif_dns_info_t dns_info = {0};
        if (esp_netif_get_dns_info(s_sta_netif, ESP_NETIF_DNS_MAIN, &dns_info) == ESP_OK &&
            dns_info.ip.type == ESP_IPADDR_TYPE_V4 && dns_info.ip.u_addr.ip4.addr != 0) {
            s_sta_dns = dns_info.ip.u_addr.ip4;
        }
        ESP_LOGI(TAG, "Wi-Fi GOT IP: " IPSTR " (DNS: " IPSTR ")",
                 IP2STR(&s_sta_ip), IP2STR(&s_sta_dns));

        /* Update DNS for next PPP session if not currently up */
        if (!atomic_load(&s_ppp_up) && s_ppp_netif) {
            configure_ppp_server_params();
        }
        setup_napt_portmaps();
    } else if (id == IP_EVENT_PPP_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)data;
        atomic_store(&s_ppp_up, true);
        ESP_LOGI(TAG, "PPP UP! Local=" IPSTR " Mask=" IPSTR " Peer=" IPSTR,
                 IP2STR(&event->ip_info.ip), IP2STR(&event->ip_info.netmask), IP2STR(&event->ip_info.gw));

        /* Ensure Wi-Fi STA stays the default route for outbound NAT traffic */
        if (s_sta_netif) {
            esp_netif_set_default_netif(s_sta_netif);
        }

        esp_err_t err = esp_netif_napt_enable(s_ppp_netif);
        if (err == ESP_OK) {
            atomic_store(&s_napt_on, true);
            ESP_LOGI(TAG, "NAPT enabled on PPP interface (default_netif=%p, sta=%p, ppp=%p)",
                     esp_netif_get_default_netif(), s_sta_netif, s_ppp_netif);
            setup_napt_portmaps();
        } else {
            ESP_LOGE(TAG, "esp_netif_napt_enable failed: %s", esp_err_to_name(err));
        }
    } else if (id == IP_EVENT_PPP_LOST_IP) {
        atomic_store(&s_ppp_up, false);
        atomic_store(&s_napt_on, false);
        ESP_LOGW(TAG, "PPP LOST IP");
    }
}

static void on_ppp_status(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    ESP_LOGI(TAG, "PPP status event: 0x%lx", (unsigned long)id);
    if (id == NETIF_PPP_PHASE_DEAD ||
        id == NETIF_PPP_ERRORPEERDEAD ||
        id == NETIF_PPP_ERRORUSER ||
        id == NETIF_PPP_ERRORCONNECT) {
        atomic_store(&s_ppp_up, false);
        atomic_store(&s_napt_on, false);
        if (s_ppp_restart_sem) {
            xSemaphoreGive(s_ppp_restart_sem);
        }
    }
}

/* ---------- Init helpers ---------- */
static void init_wifi_sta(void)
{
    s_sta_netif = esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &on_wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &on_ip_event, NULL));

    wifi_config_t wifi_cfg = {0};
    strncpy((char *)wifi_cfg.sta.ssid, s_cfg.ssid, sizeof(wifi_cfg.sta.ssid) - 1);
    strncpy((char *)wifi_cfg.sta.password, s_cfg.password, sizeof(wifi_cfg.sta.password) - 1);
    wifi_cfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    wifi_cfg.sta.pmf_cfg.capable = false;
    wifi_cfg.sta.pmf_cfg.required = false;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
    /* Keep Wi-Fi responsive for low latency */
    esp_wifi_set_ps(WIFI_PS_NONE);
}

static void init_ppp_server(void)
{
    const uart_config_t uart_cfg = {
        .baud_rate = (int)s_cfg.baud_rate,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(BOARD_PPP_UART_PORT, 8192, 4096, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(BOARD_PPP_UART_PORT, &uart_cfg));
    ESP_ERROR_CHECK(uart_set_pin(BOARD_PPP_UART_PORT,
                                 CONFIG_GW_PPP_TX_GPIO,
                                 CONFIG_GW_PPP_RX_GPIO,
                                 UART_PIN_NO_CHANGE,
                                 UART_PIN_NO_CHANGE));
    /* Enable internal pull-up on RX pin so floating wire doesn't pick up noise */
    gpio_set_pull_mode(CONFIG_GW_PPP_RX_GPIO, GPIO_PULLUP_ONLY);

    esp_netif_config_t netif_ppp_cfg = ESP_NETIF_DEFAULT_PPP();
    s_ppp_netif = esp_netif_new(&netif_ppp_cfg);
    assert(s_ppp_netif);

    s_uart_driver.base.post_attach = ppp_uart_post_attach;
    ESP_ERROR_CHECK(esp_netif_attach(s_ppp_netif, &s_uart_driver));

    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_PPP_GOT_IP, &on_ip_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_PPP_LOST_IP, &on_ip_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(NETIF_PPP_STATUS, ESP_EVENT_ANY_ID, &on_ppp_status, NULL));

    s_ppp_restart_sem = xSemaphoreCreateBinary();
    xTaskCreate(ppp_restart_task, "ppp_restart", 3072, NULL, 5, NULL);
    xTaskCreate(ppp_uart_rx_task, "ppp_uart_rx", 4096, NULL, 6, NULL);

    start_ppp_listen();
}

/* ---------- OLED & Button UI ---------- */
static void fmt_bytes(char *out, size_t n, uint32_t bytes)
{
    if (bytes >= 1024U * 1024U) {
        snprintf(out, n, "%luM", (unsigned long)(bytes / (1024U * 1024U)));
    } else if (bytes >= 1024U) {
        snprintf(out, n, "%luK", (unsigned long)(bytes / 1024U));
    } else {
        snprintf(out, n, "%luB", (unsigned long)bytes);
    }
}

static void ui_task(void *arg)
{
    int page = 0;
    bool display_on = true;
    int64_t last_activity_us = esp_timer_get_time();
    uint32_t last_total_bytes = 0;
    bool prev_btn = false;
    int64_t btn_press_us = 0;
    bool long_press_handled = false;
    uint32_t tick = 0;

    while (true) {
        int64_t now_us = esp_timer_get_time();
        bool btn = (gpio_get_level(BOARD_BTN_GPIO) == BOARD_BTN_ACTIVE_LEVEL);
        if (btn && !prev_btn) {
            btn_press_us = now_us;
            long_press_handled = false;
            last_activity_us = now_us;
            ESP_LOGI(TAG, "BOOT button pressed");
            if (!display_on && s_oled) {
                oled_set_power(s_oled, true);
                display_on = true;
            }
        } else if (btn && prev_btn && !long_press_handled) {
            if ((now_us - btn_press_us) >= 1500LL * 1000LL) {
                long_press_handled = true;
                ESP_LOGI(TAG, "BOOT long-press -> AP setup");
                wifi_portal_start_ap();
            }
        } else if (!btn && prev_btn && !long_press_handled) {
            if (!wifi_portal_is_ap_active()) {
                page = (page + 1) % 2;
                ESP_LOGI(TAG, "BOOT short-press -> page %d", page);
            }
        }
        prev_btn = btn;

        uint32_t tx = atomic_load(&s_tx_bytes);
        uint32_t rx = atomic_load(&s_rx_bytes);
        bool traffic = ((tx + rx) != last_total_bytes);
        last_total_bytes = tx + rx;
        if (traffic) {
            last_activity_us = esp_timer_get_time();
            if (!display_on && s_oled) {
                oled_set_power(s_oled, true);
                display_on = true;
            }
        }

        /* Auto screen-off after 60s idle to protect OLED */
        if (display_on && s_oled && (esp_timer_get_time() - last_activity_us) > 60LL * 1000000LL) {
            oled_set_power(s_oled, false);
            display_on = false;
        }

        /* LED: fast blink on traffic, slow heartbeat when PPP UP, off otherwise */
        bool ppp_up = atomic_load(&s_ppp_up);
        if (traffic) {
            led_set((tick & 1U) == 0);
        } else if (ppp_up) {
            led_set((tick % 10U) == 0);
        } else {
            led_set(false);
        }

        if (s_oled && display_on && (tick % 10U == 0)) {
            char line[32];
            oled_clear(s_oled);

            if (wifi_portal_is_ap_active()) {
                oled_draw_str(s_oled, 0, 0, "AP SETUP", true);
                oled_draw_str(s_oled, 0, 8, "Miyoo-WiFi", true);
                oled_draw_str(s_oled, 0, 16, "192.168.4.1", true);
                oled_draw_str(s_oled, 0, 24, "OPEN HTTP", true);
                oled_draw_str(s_oled, 0, 32, "RST=CANCEL", true);
            } else if (page == 0) {
                bool wifi_up = atomic_load(&s_wifi_up);
                wifi_ap_record_t ap = {0};
                if (wifi_up && esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
                    snprintf(line, sizeof(line), "W:OK %ddB", ap.rssi);
                } else {
                    snprintf(line, sizeof(line), "W:%s", wifi_up ? "OK" : "WAIT..");
                }
                oled_draw_str(s_oled, 0, 0, line, true);

                if (wifi_up && s_sta_ip.addr != 0) {
                    uint8_t *b = (uint8_t *)&s_sta_ip.addr;
                    snprintf(line, sizeof(line), "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
                    if (strlen(line) > 12) {
                        snprintf(line, sizeof(line), "..%u.%u", b[2], b[3]);
                    }
                } else {
                    snprintf(line, sizeof(line), "IP:---");
                }
                oled_draw_str(s_oled, 0, 8, line, true);

                snprintf(line, sizeof(line), "P:%s%s",
                         ppp_up ? "UP" : "WAIT",
                         atomic_load(&s_napt_on) ? " NAT" : "");
                oled_draw_str(s_oled, 0, 16, line, true);

                snprintf(line, sizeof(line), "%lubps", (unsigned long)s_cfg.baud_rate);
                oled_draw_str(s_oled, 0, 24, line, true);

                char txs[8], rxs[8];
                fmt_bytes(txs, sizeof(txs), tx);
                fmt_bytes(rxs, sizeof(rxs), rx);
                snprintf(line, sizeof(line), "T:%s R:%s", txs, rxs);
                oled_draw_str(s_oled, 0, 32, line, true);
            } else {
                oled_draw_str(s_oled, 0, 0, "MIYOO PPP GW", true);
                snprintf(line, sizeof(line), "TX:G%d RX:G%d", CONFIG_GW_PPP_TX_GPIO, CONFIG_GW_PPP_RX_GPIO);
                oled_draw_str(s_oled, 0, 8, line, true);
                oled_draw_str(s_oled, 0, 16, CONFIG_GW_PPP_SERVER_IP, true);
                oled_draw_str(s_oled, 0, 24, CONFIG_GW_PPP_CLIENT_IP, true);
                oled_draw_str(s_oled, 0, 32, "HOLD=AP CFG", true);
            }

            oled_refresh(s_oled);
        }

        tick++;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

void app_main(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);
    ESP_ERROR_CHECK(gw_config_load(&s_cfg));

    /* Init LED & BOOT button */
    gpio_config_t led_cfg = {
        .pin_bit_mask = 1ULL << BOARD_LED_GPIO,
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&led_cfg);
    led_set(false);

    gpio_config_t btn_cfg = {
        .pin_bit_mask = 1ULL << BOARD_BTN_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&btn_cfg);

    /* Init 0.42" OLED */
    oled_config_t oled_cfg = {
        .i2c_port = BOARD_OLED_I2C_PORT,
        .sda_gpio = BOARD_OLED_SDA_GPIO,
        .scl_gpio = BOARD_OLED_SCL_GPIO,
        .i2c_addr = BOARD_OLED_I2C_ADDR,
        .clk_speed_hz = BOARD_OLED_I2C_FREQ_HZ,
    };
    if (oled_init(&oled_cfg, &s_oled) != ESP_OK) {
        ESP_LOGW(TAG, "OLED init failed, continuing headless");
        s_oled = NULL;
    }

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    init_wifi_sta();
    init_ppp_server();
    wifi_portal_init_httpd(&s_cfg, get_gw_status, apply_wifi_config);

    xTaskCreate(ui_task, "ui_task", 3072, NULL, 3, NULL);
}
