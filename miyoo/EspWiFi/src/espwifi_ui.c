#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <netinet/in.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

/* Miyoo Mini button Linux keycodes (from /dev/input/event0) */
#define MM_UP      KEY_UP
#define MM_DOWN    KEY_DOWN
#define MM_LEFT    KEY_LEFT
#define MM_RIGHT   KEY_RIGHT
#define MM_A       KEY_SPACE
#define MM_B       KEY_LEFTCTRL
#define MM_X       KEY_LEFTSHIFT
#define MM_Y       KEY_LEFTALT
#define MM_L1      KEY_E
#define MM_R1      KEY_T
#define MM_START   KEY_ENTER
#define MM_SELECT  KEY_RIGHTCTRL
#define MM_MENU    KEY_ESC

#define ESP_GW_IP   "192.168.77.1"
#define ESP_GW_PORT 80

/* Colors (0x00RRGGBB) */
#define COL_BG       0x12151C
#define COL_CARD     0x1C222D
#define COL_HEADER   0x0D1017
#define COL_BORDER   0x2D3748
#define COL_ACCENT   0x0288D1
#define COL_ACCENT2  0x29B6F6
#define COL_GREEN    0x2ECC71
#define COL_YELLOW   0xF1C40F
#define COL_RED      0xE74C3C
#define COL_TEXT     0xECF0F1
#define COL_MUTED    0x8A99AD
#define COL_KEY_BG   0x232B38
#define COL_KEY_SEL  0x0288D1

/* Compact 5x7 ASCII font (0x20..0x7E) */
static const uint8_t s_font5x7[95][5] = {
    {0x00,0x00,0x00,0x00,0x00},{0x00,0x00,0x5F,0x00,0x00},{0x00,0x07,0x00,0x07,0x00},
    {0x14,0x7F,0x14,0x7F,0x14},{0x24,0x2A,0x7F,0x2A,0x12},{0x23,0x13,0x08,0x64,0x62},
    {0x36,0x49,0x55,0x22,0x50},{0x00,0x05,0x03,0x00,0x00},{0x00,0x1C,0x22,0x41,0x00},
    {0x00,0x41,0x22,0x1C,0x00},{0x14,0x08,0x3E,0x08,0x14},{0x08,0x08,0x3E,0x08,0x08},
    {0x00,0x50,0x30,0x00,0x00},{0x08,0x08,0x08,0x08,0x08},{0x00,0x60,0x60,0x00,0x00},
    {0x20,0x10,0x08,0x04,0x02},{0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},
    {0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4B,0x31},{0x18,0x14,0x12,0x7F,0x10},
    {0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x30},{0x01,0x71,0x09,0x05,0x03},
    {0x36,0x49,0x49,0x49,0x36},{0x06,0x49,0x49,0x29,0x1E},{0x00,0x36,0x36,0x00,0x00},
    {0x00,0x56,0x36,0x00,0x00},{0x08,0x14,0x22,0x41,0x00},{0x14,0x14,0x14,0x14,0x14},
    {0x00,0x41,0x22,0x14,0x08},{0x02,0x01,0x51,0x09,0x06},{0x32,0x49,0x79,0x41,0x3E},
    {0x7E,0x11,0x11,0x11,0x7E},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},
    {0x7F,0x41,0x41,0x22,0x1C},{0x7F,0x49,0x49,0x49,0x41},{0x7F,0x09,0x09,0x09,0x01},
    {0x3E,0x41,0x49,0x49,0x7A},{0x7F,0x08,0x08,0x08,0x7F},{0x00,0x41,0x7F,0x41,0x00},
    {0x20,0x40,0x41,0x3F,0x01},{0x7F,0x08,0x14,0x22,0x41},{0x7F,0x40,0x40,0x40,0x40},
    {0x7F,0x02,0x0C,0x02,0x7F},{0x7F,0x04,0x08,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},
    {0x7F,0x09,0x09,0x09,0x06},{0x3E,0x41,0x51,0x21,0x5E},{0x7F,0x09,0x19,0x29,0x46},
    {0x46,0x49,0x49,0x49,0x31},{0x01,0x01,0x7F,0x01,0x01},{0x3F,0x40,0x40,0x40,0x3F},
    {0x1F,0x20,0x40,0x20,0x1F},{0x3F,0x40,0x38,0x40,0x3F},{0x63,0x14,0x08,0x14,0x63},
    {0x07,0x08,0x70,0x08,0x07},{0x61,0x51,0x49,0x45,0x43},{0x00,0x7F,0x41,0x41,0x00},
    {0x02,0x04,0x08,0x10,0x20},{0x00,0x41,0x41,0x7F,0x00},{0x04,0x02,0x01,0x02,0x04},
    {0x40,0x40,0x40,0x40,0x40},{0x00,0x01,0x02,0x04,0x00},{0x20,0x54,0x54,0x54,0x78},
    {0x7F,0x48,0x44,0x44,0x38},{0x38,0x44,0x44,0x44,0x20},{0x38,0x44,0x44,0x48,0x7F},
    {0x38,0x54,0x54,0x54,0x18},{0x08,0x7E,0x09,0x01,0x02},{0x0C,0x52,0x52,0x52,0x3E},
    {0x7F,0x08,0x04,0x04,0x78},{0x00,0x44,0x7D,0x40,0x00},{0x20,0x40,0x44,0x3D,0x00},
    {0x7F,0x10,0x28,0x44,0x00},{0x00,0x41,0x7F,0x40,0x00},{0x7C,0x04,0x18,0x04,0x78},
    {0x7C,0x08,0x04,0x04,0x78},{0x38,0x44,0x44,0x44,0x38},{0x7C,0x14,0x14,0x14,0x08},
    {0x08,0x14,0x14,0x18,0x7C},{0x7C,0x08,0x04,0x04,0x08},{0x48,0x54,0x54,0x54,0x20},
    {0x04,0x3F,0x44,0x40,0x20},{0x3C,0x40,0x40,0x20,0x7C},{0x1C,0x20,0x40,0x20,0x1C},
    {0x3C,0x40,0x30,0x40,0x3C},{0x44,0x28,0x10,0x28,0x44},{0x0C,0x50,0x50,0x50,0x3C},
    {0x44,0x64,0x54,0x4C,0x44},{0x00,0x08,0x36,0x41,0x00},{0x00,0x00,0x7F,0x00,0x00},
    {0x00,0x41,0x36,0x08,0x00},{0x10,0x08,0x08,0x10,0x08},
};

/* ---------- Framebuffer ---------- */
typedef struct {
    int fd;
    int width;
    int height;
    int bpp;
    int stride;
    int yoffset;
    bool rotate180;
    uint8_t *mmap_ptr;
    size_t mmap_size;
    uint32_t *canvas;
} fb_ctx_t;

static fb_ctx_t s_fb = {.fd = -1, .rotate180 = true};

static bool fb_init(void)
{
    s_fb.fd = open("/dev/fb0", O_RDWR);
    if (s_fb.fd < 0) return false;

    struct fb_var_screeninfo vinfo;
    struct fb_fix_screeninfo finfo;
    if (ioctl(s_fb.fd, FBIOGET_VSCREENINFO, &vinfo) < 0 ||
        ioctl(s_fb.fd, FBIOGET_FSCREENINFO, &finfo) < 0) {
        close(s_fb.fd);
        return false;
    }

    s_fb.width = (int)vinfo.xres;
    s_fb.height = (int)vinfo.yres;
    s_fb.bpp = (int)vinfo.bits_per_pixel;
    s_fb.stride = (int)finfo.line_length;
    s_fb.yoffset = (int)vinfo.yoffset;
    s_fb.mmap_size = finfo.smem_len;

    const char *rot = getenv("ESPWIFI_ROTATE");
    if (rot && strcmp(rot, "0") == 0) {
        s_fb.rotate180 = false;
    }

    s_fb.mmap_ptr = mmap(NULL, s_fb.mmap_size, PROT_READ | PROT_WRITE, MAP_SHARED, s_fb.fd, 0);
    if (s_fb.mmap_ptr == MAP_FAILED) {
        close(s_fb.fd);
        return false;
    }
    s_fb.canvas = calloc((size_t)(s_fb.width * s_fb.height), sizeof(uint32_t));
    return s_fb.canvas != NULL;
}

static void fb_deinit(void)
{
    if (s_fb.canvas) free(s_fb.canvas);
    if (s_fb.mmap_ptr && s_fb.mmap_ptr != MAP_FAILED) munmap(s_fb.mmap_ptr, s_fb.mmap_size);
    if (s_fb.fd >= 0) close(s_fb.fd);
}

static void fb_present(void)
{
    struct fb_var_screeninfo vinfo;
    if (ioctl(s_fb.fd, FBIOGET_VSCREENINFO, &vinfo) == 0) {
        s_fb.yoffset = (int)vinfo.yoffset;
    }
    int w = s_fb.width;
    int h = s_fb.height;
    for (int y = 0; y < h; y++) {
        int dy = s_fb.rotate180 ? (h - 1 - y) : y;
        uint32_t *dst = (uint32_t *)(s_fb.mmap_ptr + (size_t)(dy + s_fb.yoffset) * (size_t)s_fb.stride);
        const uint32_t *src = &s_fb.canvas[y * w];
        if (s_fb.rotate180) {
            for (int x = 0; x < w; x++) {
                dst[w - 1 - x] = src[x] | 0xFF000000U;
            }
        } else {
            for (int x = 0; x < w; x++) {
                dst[x] = src[x] | 0xFF000000U;
            }
        }
    }
}

static void draw_rect(int x, int y, int w, int h, uint32_t col)
{
    for (int j = y; j < y + h; j++) {
        if (j < 0 || j >= s_fb.height) continue;
        for (int i = x; i < x + w; i++) {
            if (i < 0 || i >= s_fb.width) continue;
            s_fb.canvas[j * s_fb.width + i] = col;
        }
    }
}

static void draw_frame(int x, int y, int w, int h, uint32_t col)
{
    draw_rect(x, y, w, 2, col);
    draw_rect(x, y + h - 2, w, 2, col);
    draw_rect(x, y, 2, h, col);
    draw_rect(x + w - 2, y, 2, h, col);
}

static void draw_char(int x, int y, char c, uint32_t col, int scale)
{
    if (c < 0x20 || c > 0x7E) c = '?';
    const uint8_t *g = s_font5x7[(int)c - 0x20];
    for (int cx = 0; cx < 5; cx++) {
        uint8_t bits = g[cx];
        for (int cy = 0; cy < 7; cy++) {
            if (bits & (1U << cy)) {
                draw_rect(x + cx * scale, y + cy * scale, scale, scale, col);
            }
        }
    }
}

static void draw_str(int x, int y, const char *s, uint32_t col, int scale)
{
    int cur = x;
    while (*s) {
        draw_char(cur, y, *s++, col, scale);
        cur += 6 * scale;
    }
}

static void draw_str_trunc(int x, int y, const char *s, int max_chars, uint32_t col, int scale)
{
    char buf[96];
    if (max_chars >= (int)sizeof(buf)) max_chars = (int)sizeof(buf) - 1;
    strncpy(buf, s, (size_t)max_chars);
    buf[max_chars] = '\0';
    draw_str(x, y, buf, col, scale);
}

/* ---------- Simple HTTP Client to ESP32-C3 (192.168.77.1:80) ---------- */
static void url_encode(const char *src, char *dst, size_t dst_len)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t j = 0;
    for (size_t i = 0; src[i] && j + 4 < dst_len; i++) {
        unsigned char c = (unsigned char)src[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            dst[j++] = (char)c;
        } else {
            dst[j++] = '%';
            dst[j++] = hex[c >> 4];
            dst[j++] = hex[c & 0x0F];
        }
    }
    dst[j] = '\0';
}

static int http_request(const char *method, const char *path, const char *body,
                        char *resp_out, size_t resp_size, int timeout_sec)
{
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) return -1;

    struct timeval tv = {.tv_sec = timeout_sec, .tv_usec = 0};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(ESP_GW_PORT);
    inet_pton(AF_INET, ESP_GW_IP, &addr.sin_addr);

    if (connect(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(sock);
        return -1;
    }

    char req[1024];
    int blen = body ? (int)strlen(body) : 0;
    int rlen = snprintf(req, sizeof(req),
                        "%s %s HTTP/1.0\r\nHost: %s\r\n"
                        "Content-Type: application/x-www-form-urlencoded\r\n"
                        "Content-Length: %d\r\nConnection: close\r\n\r\n%s",
                        method, path, ESP_GW_IP, blen, body ? body : "");

    if (send(sock, req, (size_t)rlen, 0) < 0) {
        close(sock);
        return -1;
    }

    char raw[4096];
    size_t total = 0;
    while (total + 1 < sizeof(raw)) {
        ssize_t n = recv(sock, raw + total, sizeof(raw) - 1 - total, 0);
        if (n <= 0) break;
        total += (size_t)n;
    }
    raw[total] = '\0';
    close(sock);

    char *sep = strstr(raw, "\r\n\r\n");
    const char *payload = sep ? (sep + 4) : raw;
    if (resp_out && resp_size > 0) {
        strncpy(resp_out, payload, resp_size - 1);
        resp_out[resp_size - 1] = '\0';
    }
    return (total > 0) ? 0 : -1;
}

static void json_get_str(const char *json, const char *key, char *out, size_t out_len)
{
    char pat[48];
    snprintf(pat, sizeof(pat), "\"%s\":\"", key);
    const char *p = strstr(json, pat);
    if (!p) return;
    p += strlen(pat);
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < out_len) {
        out[i++] = *p++;
    }
    out[i] = '\0';
}

static int json_get_int(const char *json, const char *key, int def_val)
{
    char pat[48];
    snprintf(pat, sizeof(pat), "\"%s\":", key);
    const char *p = strstr(json, pat);
    if (!p) return def_val;
    return atoi(p + strlen(pat));
}

/* ---------- App State ---------- */
typedef struct {
    char ssid[33];
    char auth[8];
    int rssi;
} wifi_ap_t;

typedef enum {
    VIEW_MAIN = 0,
    VIEW_SCAN,
    VIEW_OSK,
} view_t;

static char s_app_dir[256] = ".";
static bool s_ppp_up = false;
static char s_ppp_ip[24] = "---";
static bool s_esp_online = false;
static bool s_wifi_up = false;
static char s_wifi_ssid[33] = "---";
static char s_wifi_ip[24] = "0.0.0.0";
static int s_wifi_rssi = 0;
static int s_esp_baud = 921600;
static char s_toast[80] = "Ready";

static wifi_ap_t s_aps[16];
static int s_ap_count = 0;
static int s_ap_sel = 0;

/* OSK state */
static char s_target_ssid[33] = "";
static char s_password[65] = "";
static int s_osk_page = 0;
static int s_osk_row = 1;
static int s_osk_col = 0;

static const char *s_osk_pages[3][4] = {
    { "1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm._/" },
    { "1234567890", "QWERTYUIOP", "ASDFGHJKL_", "ZXCVBNM!@#" },
    { "!@#$%^&*()", "-_=+[]{}\\|", ";:'\",.<>/?", "~`        " },
};
static const char *s_osk_names[3] = { "abc", "ABC", "#+=" };

static void refresh_status(void)
{
    s_ppp_up = false;
    strcpy(s_ppp_ip, "---");

    FILE *fp = popen("ifconfig ppp0 2>/dev/null | sed -n 's/.*inet addr:\\([0-9.]*\\).*/\\1/p'", "r");
    if (fp) {
        char buf[32] = {0};
        if (fgets(buf, sizeof(buf), fp)) {
            char *nl = strchr(buf, '\n');
            if (nl) *nl = '\0';
            if (buf[0]) {
                s_ppp_up = true;
                strncpy(s_ppp_ip, buf, sizeof(s_ppp_ip) - 1);
            }
        }
        pclose(fp);
    }

    s_esp_online = false;
    if (s_ppp_up) {
        char resp[512] = {0};
        if (http_request("GET", "/status", NULL, resp, sizeof(resp), 2) == 0 && resp[0] == '{') {
            s_esp_online = true;
            s_wifi_up = (strstr(resp, "\"wifi_up\":true") != NULL);
            json_get_str(resp, "ssid", s_wifi_ssid, sizeof(s_wifi_ssid));
            json_get_str(resp, "ip", s_wifi_ip, sizeof(s_wifi_ip));
            s_wifi_rssi = json_get_int(resp, "rssi", 0);
            s_esp_baud = json_get_int(resp, "baud", 921600);
        }
    }
}

static void render_busy(const char *msg)
{
    draw_rect(120, 190, 400, 100, COL_CARD);
    draw_frame(120, 190, 400, 100, COL_ACCENT2);
    draw_str_trunc(145, 228, msg, 30, COL_TEXT, 2);
    fb_present();
}

static void run_ppp_ctl(const char *action)
{
    char cmd[320];
    snprintf(cmd, sizeof(cmd), "%s/ppp_ctl.sh %s >/dev/null 2>&1", s_app_dir, action);
    render_busy(strcmp(action, "start") == 0 ? "Dialing ESP32 PPP..." : "Stopping PPP...");
    int rc = system(cmd);
    refresh_status();
    if (strcmp(action, "start") == 0) {
        if (s_ppp_up) {
            snprintf(s_toast, sizeof(s_toast), "PPP UP (%s)", s_ppp_ip);
        } else {
            snprintf(s_toast, sizeof(s_toast), "PPP dial failed (rc=%d)", rc);
        }
    } else {
        snprintf(s_toast, sizeof(s_toast), "PPP Disconnected");
    }
}

static bool do_wifi_scan(void)
{
    if (!s_ppp_up) {
        snprintf(s_toast, sizeof(s_toast), "Start PPP first!");
        return false;
    }
    render_busy("Scanning 2.4GHz Wi-Fi...");
    char resp[2048] = {0};
    if (http_request("GET", "/scan.txt", NULL, resp, sizeof(resp), 8) != 0) {
        snprintf(s_toast, sizeof(s_toast), "Scan failed (ESP unreachable)");
        return false;
    }
    s_ap_count = 0;
    s_ap_sel = 0;
    char *line = strtok(resp, "\n");
    while (line && s_ap_count < 16) {
        char *t1 = strchr(line, '\t');
        char *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
        if (t1 && t2) {
            *t1 = '\0';
            *t2 = '\0';
            s_aps[s_ap_count].rssi = atoi(line);
            strncpy(s_aps[s_ap_count].auth, t1 + 1, sizeof(s_aps[s_ap_count].auth) - 1);
            strncpy(s_aps[s_ap_count].ssid, t2 + 1, sizeof(s_aps[s_ap_count].ssid) - 1);
            s_ap_count++;
        }
        line = strtok(NULL, "\n");
    }
    snprintf(s_toast, sizeof(s_toast), "Found %d networks", s_ap_count);
    return true;
}

static void do_wifi_connect(const char *ssid, const char *pass)
{
    render_busy("Applying Wi-Fi to ESP32...");
    char enc_ssid[128], enc_pass[256], body[420], resp[256];
    url_encode(ssid, enc_ssid, sizeof(enc_ssid));
    url_encode(pass, enc_pass, sizeof(enc_pass));
    snprintf(body, sizeof(body), "ssid=%s&pass=%s", enc_ssid, enc_pass);

    if (http_request("POST", "/save", body, resp, sizeof(resp), 5) == 0) {
        snprintf(s_toast, sizeof(s_toast), "Connecting to %s...", ssid);
        for (int i = 0; i < 6; i++) {
            sleep(1);
            refresh_status();
            if (s_wifi_up && strcmp(s_wifi_ssid, ssid) == 0) {
                snprintf(s_toast, sizeof(s_toast), "Connected! IP: %s", s_wifi_ip);
                return;
            }
        }
    } else {
        snprintf(s_toast, sizeof(s_toast), "Failed to send Wi-Fi config");
    }
}

/* ---------- Rendering ---------- */
static void draw_header(const char *title)
{
    draw_rect(0, 0, 640, 480, COL_BG);
    draw_rect(0, 0, 640, 52, COL_HEADER);
    draw_rect(0, 50, 640, 2, COL_BORDER);
    draw_str(20, 14, title, COL_ACCENT2, 3);

    const char *badge = s_ppp_up ? "PPP:UP" : "PPP:OFF";
    uint32_t bcol = s_ppp_up ? COL_GREEN : COL_MUTED;
    draw_rect(510, 12, 112, 28, COL_CARD);
    draw_frame(510, 12, 112, 28, bcol);
    draw_str(524, 19, badge, bcol, 2);
}

static void draw_footer(const char *hints)
{
    draw_rect(0, 434, 640, 46, COL_HEADER);
    draw_rect(0, 434, 640, 2, COL_BORDER);
    draw_str_trunc(16, 450, hints, 50, COL_MUTED, 2);
}

static void render_main(int sel)
{
    draw_header("ESP32 Wi-Fi");

    /* Status card */
    draw_rect(20, 66, 600, 108, COL_CARD);
    draw_frame(20, 66, 600, 108, COL_BORDER);

    char line[96];
    snprintf(line, sizeof(line), "Wi-Fi: %s  (%s)",
             s_esp_online ? s_wifi_ssid : "ESP32 Not Connected",
             s_wifi_up ? "ONLINE" : "OFFLINE");
    draw_str_trunc(36, 82, line, 46, s_wifi_up ? COL_GREEN : COL_YELLOW, 2);

    snprintf(line, sizeof(line), "STA IP: %-16s  RSSI: %d dBm",
             s_esp_online ? s_wifi_ip : "---", s_wifi_rssi);
    draw_str_trunc(36, 112, line, 46, COL_TEXT, 2);

    snprintf(line, sizeof(line), "PPP IP: %-16s  Baud: %d", s_ppp_ip, s_esp_baud);
    draw_str_trunc(36, 142, line, 46, COL_MUTED, 2);

    /* Menu items */
    const char *items[4] = {
        s_ppp_up ? "Disconnect PPP Link" : "Connect PPP Link",
        "Scan & Connect Wi-Fi (OSK)",
        "Refresh Status",
        "Exit",
    };

    for (int i = 0; i < 4; i++) {
        int y = 192 + i * 50;
        bool active = (i == sel);
        draw_rect(20, y, 600, 42, active ? COL_ACCENT : COL_CARD);
        draw_frame(20, y, 600, 42, active ? COL_ACCENT2 : COL_BORDER);
        draw_str(38, y + 14, items[i], active ? 0xFFFFFF : COL_TEXT, 2);
    }

    draw_str_trunc(24, 404, s_toast, 48, COL_ACCENT2, 2);
    draw_footer("[UP/DN]Move [A]Select [X]Refresh [MENU]Exit");
    fb_present();
}

static void render_scan(void)
{
    draw_header("Select Wi-Fi");

    if (s_ap_count == 0) {
        draw_str(160, 210, "No 2.4GHz networks found", COL_YELLOW, 2);
        draw_str(170, 245, "Press [X] to scan again", COL_MUTED, 2);
    } else {
        int max_vis = 7;
        int start = 0;
        if (s_ap_sel >= max_vis) start = s_ap_sel - max_vis + 1;
        for (int i = 0; i < max_vis && (start + i) < s_ap_count; i++) {
            int idx = start + i;
            int y = 66 + i * 50;
            bool active = (idx == s_ap_sel);
            draw_rect(20, y, 600, 44, active ? COL_ACCENT : COL_CARD);
            draw_frame(20, y, 600, 44, active ? COL_ACCENT2 : COL_BORDER);

            draw_str_trunc(34, y + 14, s_aps[idx].ssid, 28, active ? 0xFFFFFF : COL_TEXT, 2);

            char meta[32];
            snprintf(meta, sizeof(meta), "%s %ddBm", s_aps[idx].auth, s_aps[idx].rssi);
            draw_str(440, y + 14, meta, active ? 0xFFFFFF : COL_MUTED, 2);
        }
    }

    draw_footer("[UP/DN]Select [A]Password [X]Rescan [B]Back");
    fb_present();
}

static void render_osk(void)
{
    draw_header("Wi-Fi Password");

    char hdr[64];
    snprintf(hdr, sizeof(hdr), "SSID: %s", s_target_ssid);
    draw_str_trunc(22, 64, hdr, 46, COL_ACCENT2, 2);

    /* Password input box */
    draw_rect(20, 94, 600, 46, COL_CARD);
    draw_frame(20, 94, 600, 46, COL_ACCENT2);
    char shown[72];
    size_t plen = strlen(s_password);
    const char *pstart = (plen > 42) ? (s_password + plen - 42) : s_password;
    snprintf(shown, sizeof(shown), "%s_", pstart);
    draw_str(34, 110, shown, 0xFFFFFF, 2);

    /* Mode indicator */
    char mode_lbl[32];
    snprintf(mode_lbl, sizeof(mode_lbl), "Mode: [%s] (L1/R1)", s_osk_names[s_osk_page]);
    draw_str(22, 152, mode_lbl, COL_MUTED, 2);
    draw_str(390, 152, "[START] Connect", COL_GREEN, 2);

    /* 4x10 Key Grid */
    const int gx = 20, gy = 182, kw = 58, kh = 54, gap = 2;
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 10; c++) {
            int x = gx + c * (kw + gap);
            int y = gy + r * (kh + gap);
            bool sel = (r == s_osk_row && c == s_osk_col);
            draw_rect(x, y, kw, kh, sel ? COL_KEY_SEL : COL_KEY_BG);
            draw_frame(x, y, kw, kh, sel ? 0xFFFFFF : COL_BORDER);

            char ch = s_osk_pages[s_osk_page][r][c];
            if (ch == ' ') {
                draw_str(x + 10, y + 20, "SPC", sel ? 0xFFFFFF : COL_MUTED, 2);
            } else {
                draw_char(x + 21, y + 16, ch, sel ? 0xFFFFFF : COL_TEXT, 3);
            }
        }
    }

    draw_footer("[A]Type [B]Del [L1/R1]Mode [START]OK [MENU]Back");
    fb_present();
}

int main(int argc, char **argv)
{
    if (argc > 1) {
        strncpy(s_app_dir, argv[1], sizeof(s_app_dir) - 1);
    }

    if (!fb_init()) {
        fprintf(stderr, "Failed to open /dev/fb0\n");
        return 1;
    }

    int evfd = open("/dev/input/event0", O_RDONLY);
    if (evfd < 0) {
        fprintf(stderr, "Failed to open /dev/input/event0\n");
        fb_deinit();
        return 1;
    }

    render_busy("Checking ESP32 Wi-Fi...");
    refresh_status();
    if (!s_ppp_up) {
        /* Auto-dial PPP on launch if not up */
        run_ppp_ctl("start");
    }

    view_t view = VIEW_MAIN;
    int main_sel = 0;
    bool running = true;

    while (running) {
        if (view == VIEW_MAIN) render_main(main_sel);
        else if (view == VIEW_SCAN) render_scan();
        else if (view == VIEW_OSK) render_osk();

        struct input_event ev;
        ssize_t n = read(evfd, &ev, sizeof(ev));
        if (n != (ssize_t)sizeof(ev)) continue;
        if (ev.type != EV_KEY || (ev.value != 1 && ev.value != 2)) continue;

        if (view == VIEW_MAIN) {
            if (ev.code == MM_UP) main_sel = (main_sel + 3) % 4;
            else if (ev.code == MM_DOWN) main_sel = (main_sel + 1) % 4;
            else if (ev.code == MM_X) {
                render_busy("Refreshing...");
                refresh_status();
                snprintf(s_toast, sizeof(s_toast), s_esp_online ? "Status updated" : "ESP32 not responding");
            } else if (ev.code == MM_MENU || ev.code == MM_B || ev.code == MM_SELECT) {
                running = false;
            } else if (ev.code == MM_A) {
                if (main_sel == 0) {
                    run_ppp_ctl(s_ppp_up ? "stop" : "start");
                } else if (main_sel == 1) {
                    if (do_wifi_scan()) {
                        view = VIEW_SCAN;
                    }
                } else if (main_sel == 2) {
                    render_busy("Refreshing...");
                    refresh_status();
                } else if (main_sel == 3) {
                    running = false;
                }
            }
        } else if (view == VIEW_SCAN) {
            if (ev.code == MM_UP && s_ap_count > 0) {
                s_ap_sel = (s_ap_sel + s_ap_count - 1) % s_ap_count;
            } else if (ev.code == MM_DOWN && s_ap_count > 0) {
                s_ap_sel = (s_ap_sel + 1) % s_ap_count;
            } else if (ev.code == MM_X) {
                do_wifi_scan();
            } else if (ev.code == MM_B || ev.code == MM_MENU) {
                view = VIEW_MAIN;
            } else if (ev.code == MM_A && s_ap_count > 0) {
                strncpy(s_target_ssid, s_aps[s_ap_sel].ssid, sizeof(s_target_ssid) - 1);
                s_password[0] = '\0';
                if (strcmp(s_aps[s_ap_sel].auth, "OPEN") == 0) {
                    do_wifi_connect(s_target_ssid, "");
                    view = VIEW_MAIN;
                } else {
                    s_osk_page = 0;
                    s_osk_row = 1;
                    s_osk_col = 0;
                    view = VIEW_OSK;
                }
            }
        } else if (view == VIEW_OSK) {
            if (ev.code == MM_UP) s_osk_row = (s_osk_row + 3) % 4;
            else if (ev.code == MM_DOWN) s_osk_row = (s_osk_row + 1) % 4;
            else if (ev.code == MM_LEFT) s_osk_col = (s_osk_col + 9) % 10;
            else if (ev.code == MM_RIGHT) s_osk_col = (s_osk_col + 1) % 10;
            else if (ev.code == MM_L1) s_osk_page = (s_osk_page + 2) % 3;
            else if (ev.code == MM_R1) s_osk_page = (s_osk_page + 1) % 3;
            else if (ev.code == MM_A) {
                size_t len = strlen(s_password);
                if (len + 1 < sizeof(s_password)) {
                    s_password[len] = s_osk_pages[s_osk_page][s_osk_row][s_osk_col];
                    s_password[len + 1] = '\0';
                }
            } else if (ev.code == MM_B) {
                size_t len = strlen(s_password);
                if (len > 0) s_password[len - 1] = '\0';
            } else if (ev.code == MM_START) {
                do_wifi_connect(s_target_ssid, s_password);
                view = VIEW_MAIN;
            } else if (ev.code == MM_MENU || ev.code == MM_SELECT) {
                view = VIEW_SCAN;
            }
        }
    }

    close(evfd);
    fb_deinit();
    return 0;
}
