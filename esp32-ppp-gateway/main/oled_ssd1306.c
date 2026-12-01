#include "oled_ssd1306.h"
#include "board_pins.h"

#include <stdlib.h>
#include <string.h>
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "oled_ssd1306";

#define OLED_PAGES       (OLED_HEIGHT / 8)
#define OLED_BUF_SIZE    (OLED_WIDTH * OLED_PAGES)
#define OLED_CTRL_CMD    0x00
#define OLED_CTRL_DATA   0x40
#define OLED_I2C_TIMEOUT 100

struct oled_dev {
    i2c_master_bus_handle_t bus;
    i2c_master_dev_handle_t dev;
    uint8_t fb[OLED_BUF_SIZE];
};

/* Compact 5x7 ASCII font (0x20..0x7E) */
static const uint8_t s_font5x7[95][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, /* ' ' */
    {0x00, 0x00, 0x5F, 0x00, 0x00}, /* '!' */
    {0x00, 0x07, 0x00, 0x07, 0x00}, /* '"' */
    {0x14, 0x7F, 0x14, 0x7F, 0x14}, /* '#' */
    {0x24, 0x2A, 0x7F, 0x2A, 0x12}, /* '$' */
    {0x23, 0x13, 0x08, 0x64, 0x62}, /* '%' */
    {0x36, 0x49, 0x55, 0x22, 0x50}, /* '&' */
    {0x00, 0x05, 0x03, 0x00, 0x00}, /* '\'' */
    {0x00, 0x1C, 0x22, 0x41, 0x00}, /* '(' */
    {0x00, 0x41, 0x22, 0x1C, 0x00}, /* ')' */
    {0x14, 0x08, 0x3E, 0x08, 0x14}, /* '*' */
    {0x08, 0x08, 0x3E, 0x08, 0x08}, /* '+' */
    {0x00, 0x50, 0x30, 0x00, 0x00}, /* ',' */
    {0x08, 0x08, 0x08, 0x08, 0x08}, /* '-' */
    {0x00, 0x60, 0x60, 0x00, 0x00}, /* '.' */
    {0x20, 0x10, 0x08, 0x04, 0x02}, /* '/' */
    {0x3E, 0x51, 0x49, 0x45, 0x3E}, /* '0' */
    {0x00, 0x42, 0x7F, 0x40, 0x00}, /* '1' */
    {0x42, 0x61, 0x51, 0x49, 0x46}, /* '2' */
    {0x21, 0x41, 0x45, 0x4B, 0x31}, /* '3' */
    {0x18, 0x14, 0x12, 0x7F, 0x10}, /* '4' */
    {0x27, 0x45, 0x45, 0x45, 0x39}, /* '5' */
    {0x3C, 0x4A, 0x49, 0x49, 0x30}, /* '6' */
    {0x01, 0x71, 0x09, 0x05, 0x03}, /* '7' */
    {0x36, 0x49, 0x49, 0x49, 0x36}, /* '8' */
    {0x06, 0x49, 0x49, 0x29, 0x1E}, /* '9' */
    {0x00, 0x36, 0x36, 0x00, 0x00}, /* ':' */
    {0x00, 0x56, 0x36, 0x00, 0x00}, /* ';' */
    {0x08, 0x14, 0x22, 0x41, 0x00}, /* '<' */
    {0x14, 0x14, 0x14, 0x14, 0x14}, /* '=' */
    {0x00, 0x41, 0x22, 0x14, 0x08}, /* '>' */
    {0x02, 0x01, 0x51, 0x09, 0x06}, /* '?' */
    {0x32, 0x49, 0x79, 0x41, 0x3E}, /* '@' */
    {0x7E, 0x11, 0x11, 0x11, 0x7E}, /* 'A' */
    {0x7F, 0x49, 0x49, 0x49, 0x36}, /* 'B' */
    {0x3E, 0x41, 0x41, 0x41, 0x22}, /* 'C' */
    {0x7F, 0x41, 0x41, 0x22, 0x1C}, /* 'D' */
    {0x7F, 0x49, 0x49, 0x49, 0x41}, /* 'E' */
    {0x7F, 0x09, 0x09, 0x09, 0x01}, /* 'F' */
    {0x3E, 0x41, 0x49, 0x49, 0x7A}, /* 'G' */
    {0x7F, 0x08, 0x08, 0x08, 0x7F}, /* 'H' */
    {0x00, 0x41, 0x7F, 0x41, 0x00}, /* 'I' */
    {0x20, 0x40, 0x41, 0x3F, 0x01}, /* 'J' */
    {0x7F, 0x08, 0x14, 0x22, 0x41}, /* 'K' */
    {0x7F, 0x40, 0x40, 0x40, 0x40}, /* 'L' */
    {0x7F, 0x02, 0x0C, 0x02, 0x7F}, /* 'M' */
    {0x7F, 0x04, 0x08, 0x10, 0x7F}, /* 'N' */
    {0x3E, 0x41, 0x41, 0x41, 0x3E}, /* 'O' */
    {0x7F, 0x09, 0x09, 0x09, 0x06}, /* 'P' */
    {0x3E, 0x41, 0x51, 0x21, 0x5E}, /* 'Q' */
    {0x7F, 0x09, 0x19, 0x29, 0x46}, /* 'R' */
    {0x46, 0x49, 0x49, 0x49, 0x31}, /* 'S' */
    {0x01, 0x01, 0x7F, 0x01, 0x01}, /* 'T' */
    {0x3F, 0x40, 0x40, 0x40, 0x3F}, /* 'U' */
    {0x1F, 0x20, 0x40, 0x20, 0x1F}, /* 'V' */
    {0x3F, 0x40, 0x38, 0x40, 0x3F}, /* 'W' */
    {0x63, 0x14, 0x08, 0x14, 0x63}, /* 'X' */
    {0x07, 0x08, 0x70, 0x08, 0x07}, /* 'Y' */
    {0x61, 0x51, 0x49, 0x45, 0x43}, /* 'Z' */
    {0x00, 0x7F, 0x41, 0x41, 0x00}, /* '[' */
    {0x02, 0x04, 0x08, 0x10, 0x20}, /* '\\' */
    {0x00, 0x41, 0x41, 0x7F, 0x00}, /* ']' */
    {0x04, 0x02, 0x01, 0x02, 0x04}, /* '^' */
    {0x40, 0x40, 0x40, 0x40, 0x40}, /* '_' */
    {0x00, 0x01, 0x02, 0x04, 0x00}, /* '`' */
    {0x20, 0x54, 0x54, 0x54, 0x78}, /* 'a' */
    {0x7F, 0x48, 0x44, 0x44, 0x38}, /* 'b' */
    {0x38, 0x44, 0x44, 0x44, 0x20}, /* 'c' */
    {0x38, 0x44, 0x44, 0x48, 0x7F}, /* 'd' */
    {0x38, 0x54, 0x54, 0x54, 0x18}, /* 'e' */
    {0x08, 0x7E, 0x09, 0x01, 0x02}, /* 'f' */
    {0x0C, 0x52, 0x52, 0x52, 0x3E}, /* 'g' */
    {0x7F, 0x08, 0x04, 0x04, 0x78}, /* 'h' */
    {0x00, 0x44, 0x7D, 0x40, 0x00}, /* 'i' */
    {0x20, 0x40, 0x44, 0x3D, 0x00}, /* 'j' */
    {0x7F, 0x10, 0x28, 0x44, 0x00}, /* 'k' */
    {0x00, 0x41, 0x7F, 0x40, 0x00}, /* 'l' */
    {0x7C, 0x04, 0x18, 0x04, 0x78}, /* 'm' */
    {0x7C, 0x08, 0x04, 0x04, 0x78}, /* 'n' */
    {0x38, 0x44, 0x44, 0x44, 0x38}, /* 'o' */
    {0x7C, 0x14, 0x14, 0x14, 0x08}, /* 'p' */
    {0x08, 0x14, 0x14, 0x18, 0x7C}, /* 'q' */
    {0x7C, 0x08, 0x04, 0x04, 0x08}, /* 'r' */
    {0x48, 0x54, 0x54, 0x54, 0x20}, /* 's' */
    {0x04, 0x3F, 0x44, 0x40, 0x20}, /* 't' */
    {0x3C, 0x40, 0x40, 0x20, 0x7C}, /* 'u' */
    {0x1C, 0x20, 0x40, 0x20, 0x1C}, /* 'v' */
    {0x3C, 0x40, 0x30, 0x40, 0x3C}, /* 'w' */
    {0x44, 0x28, 0x10, 0x28, 0x44}, /* 'x' */
    {0x0C, 0x50, 0x50, 0x50, 0x3C}, /* 'y' */
    {0x44, 0x64, 0x54, 0x4C, 0x44}, /* 'z' */
    {0x00, 0x08, 0x36, 0x41, 0x00}, /* '{' */
    {0x00, 0x00, 0x7F, 0x00, 0x00}, /* '|' */
    {0x00, 0x41, 0x36, 0x08, 0x00}, /* '}' */
    {0x10, 0x08, 0x08, 0x10, 0x08}, /* '~' */
};

static esp_err_t oled_write_cmds(oled_handle_t dev, const uint8_t *cmds, size_t len)
{
    uint8_t buf[32];
    if (len + 1 > sizeof(buf)) {
        return ESP_ERR_INVALID_SIZE;
    }
    buf[0] = OLED_CTRL_CMD;
    memcpy(&buf[1], cmds, len);
    return i2c_master_transmit(dev->dev, buf, len + 1, OLED_I2C_TIMEOUT);
}

static esp_err_t oled_write_cmd(oled_handle_t dev, uint8_t cmd)
{
    uint8_t buf[2] = {OLED_CTRL_CMD, cmd};
    return i2c_master_transmit(dev->dev, buf, sizeof(buf), OLED_I2C_TIMEOUT);
}

/* Unlock SSD1306 I2C state machine if ESP32 was reset mid-transfer */
static void oled_i2c_bus_recover(gpio_num_t sda, gpio_num_t scl)
{
    gpio_config_t cfg = {
        .pin_bit_mask = (1ULL << sda) | (1ULL << scl),
        .mode = GPIO_MODE_INPUT_OUTPUT_OD,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&cfg);
    gpio_set_level(sda, 1);
    gpio_set_level(scl, 1);
    esp_rom_delay_us(10);

    for (int i = 0; i < 9; i++) {
        gpio_set_level(scl, 0);
        esp_rom_delay_us(10);
        gpio_set_level(scl, 1);
        esp_rom_delay_us(10);
    }
    /* Generate STOP condition: SDA low -> SCL high -> SDA high */
    gpio_set_level(sda, 0);
    esp_rom_delay_us(10);
    gpio_set_level(scl, 1);
    esp_rom_delay_us(10);
    gpio_set_level(sda, 1);
    esp_rom_delay_us(10);
    gpio_reset_pin(sda);
    gpio_reset_pin(scl);
}

esp_err_t oled_init(const oled_config_t *cfg, oled_handle_t *out_handle)
{
    ESP_RETURN_ON_FALSE(cfg && out_handle, ESP_ERR_INVALID_ARG, TAG, "invalid args");

    oled_i2c_bus_recover(cfg->sda_gpio, cfg->scl_gpio);

    oled_handle_t dev = calloc(1, sizeof(struct oled_dev));
    ESP_RETURN_ON_FALSE(dev, ESP_ERR_NO_MEM, TAG, "no memory");

    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = cfg->i2c_port,
        .sda_io_num = cfg->sda_gpio,
        .scl_io_num = cfg->scl_gpio,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };

    esp_err_t ret = i2c_new_master_bus(&bus_cfg, &dev->bus);
    if (ret != ESP_OK) {
        free(dev);
        return ret;
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = cfg->i2c_addr,
        .scl_speed_hz = cfg->clk_speed_hz,
    };

    ret = i2c_master_bus_add_device(dev->bus, &dev_cfg, &dev->dev);
    if (ret != ESP_OK) {
        i2c_del_master_bus(dev->bus);
        free(dev);
        return ret;
    }

    vTaskDelay(pdMS_TO_TICKS(100));

    const uint8_t init_seq[] = {
        0xAE,
        0xD5, 0xF0,
        0xA8, 0x27,
        0xD3, 0x00,
        0x40,
        0x8D, 0x95,
        0x20, 0x02,
        0xA0,
        0xC0,
        0xDA, 0x12,
        0xAD, 0x30,
        0x81, 0xFF,
        0xD9, 0x22,
        0xDB, 0x20,
        0xA4,
        0xA6,
    };

    ret = oled_write_cmds(dev, init_seq, sizeof(init_seq));
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "SSD1306 init sequence failed: %s", esp_err_to_name(ret));
        oled_deinit(dev);
        return ret;
    }

    oled_clear(dev);
    ret = oled_refresh(dev);
    if (ret != ESP_OK) {
        oled_deinit(dev);
        return ret;
    }

    vTaskDelay(pdMS_TO_TICKS(100));
    ret = oled_write_cmd(dev, 0xAF);
    if (ret != ESP_OK) {
        oled_deinit(dev);
        return ret;
    }

    *out_handle = dev;
    ESP_LOGI(TAG, "SSD1306 72x40 OLED initialized on SDA=%d SCL=%d addr=0x%02X",
             cfg->sda_gpio, cfg->scl_gpio, cfg->i2c_addr);
    return ESP_OK;
}

esp_err_t oled_deinit(oled_handle_t dev)
{
    if (!dev) {
        return ESP_OK;
    }
    if (dev->dev) {
        i2c_master_bus_rm_device(dev->dev);
    }
    if (dev->bus) {
        i2c_del_master_bus(dev->bus);
    }
    free(dev);
    return ESP_OK;
}

esp_err_t oled_refresh(oled_handle_t dev)
{
    ESP_RETURN_ON_FALSE(dev, ESP_ERR_INVALID_ARG, TAG, "null handle");

    uint8_t page_buf[1 + OLED_WIDTH];
    page_buf[0] = OLED_CTRL_DATA;

    const uint8_t col_low = (uint8_t)(0x00 | (BOARD_OLED_COL_OFFSET & 0x0F));
    const uint8_t col_high = (uint8_t)(0x10 | ((BOARD_OLED_COL_OFFSET >> 4) & 0x0F));

    for (uint8_t page = 0; page < OLED_PAGES; page++) {
        uint8_t page_cmds[3] = {
            (uint8_t)(0xB0 | page),
            col_low,
            col_high,
        };
        ESP_RETURN_ON_ERROR(oled_write_cmds(dev, page_cmds, sizeof(page_cmds)), TAG, "set page failed");

        memcpy(&page_buf[1], &dev->fb[page * OLED_WIDTH], OLED_WIDTH);
        ESP_RETURN_ON_ERROR(
            i2c_master_transmit(dev->dev, page_buf, sizeof(page_buf), OLED_I2C_TIMEOUT),
            TAG, "write page data failed");
    }

    return ESP_OK;
}

esp_err_t oled_set_power(oled_handle_t dev, bool on)
{
    ESP_RETURN_ON_FALSE(dev, ESP_ERR_INVALID_ARG, TAG, "null handle");

    if (!on) {
        const uint8_t sleep_seq[] = {0xAE, 0x8D, 0x10};
        return oled_write_cmds(dev, sleep_seq, sizeof(sleep_seq));
    }

    const uint8_t wake_pump[] = {0x8D, 0x95};
    ESP_RETURN_ON_ERROR(oled_write_cmds(dev, wake_pump, sizeof(wake_pump)), TAG, "enable charge pump failed");
    vTaskDelay(pdMS_TO_TICKS(100));
    return oled_write_cmd(dev, 0xAF);
}

esp_err_t oled_set_invert(oled_handle_t dev, bool invert)
{
    ESP_RETURN_ON_FALSE(dev, ESP_ERR_INVALID_ARG, TAG, "null handle");
    return oled_write_cmd(dev, invert ? 0xA7 : 0xA6);
}

esp_err_t oled_set_contrast(oled_handle_t dev, uint8_t contrast)
{
    ESP_RETURN_ON_FALSE(dev, ESP_ERR_INVALID_ARG, TAG, "null handle");
    uint8_t cmds[2] = {0x81, contrast};
    return oled_write_cmds(dev, cmds, sizeof(cmds));
}

void oled_clear(oled_handle_t dev)
{
    if (dev) {
        memset(dev->fb, 0x00, sizeof(dev->fb));
    }
}

void oled_fill(oled_handle_t dev, bool on)
{
    if (dev) {
        memset(dev->fb, on ? 0xFF : 0x00, sizeof(dev->fb));
    }
}

void oled_draw_pixel(oled_handle_t dev, int x, int y, bool on)
{
    if (!dev || x < 0 || x >= OLED_WIDTH || y < 0 || y >= OLED_HEIGHT) {
        return;
    }
    size_t idx = (size_t)((y / 8) * OLED_WIDTH + x);
    uint8_t mask = (uint8_t)(1U << (y & 7));
    if (on) {
        dev->fb[idx] |= mask;
    } else {
        dev->fb[idx] &= (uint8_t)(~mask);
    }
}

void oled_draw_hline(oled_handle_t dev, int x, int y, int w, bool on)
{
    for (int i = 0; i < w; i++) {
        oled_draw_pixel(dev, x + i, y, on);
    }
}

void oled_draw_vline(oled_handle_t dev, int x, int y, int h, bool on)
{
    for (int i = 0; i < h; i++) {
        oled_draw_pixel(dev, x, y + i, on);
    }
}

void oled_draw_line(oled_handle_t dev, int x0, int y0, int x1, int y1, bool on)
{
    int dx = abs(x1 - x0);
    int sx = (x0 < x1) ? 1 : -1;
    int dy = -abs(y1 - y0);
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;

    while (true) {
        oled_draw_pixel(dev, x0, y0, on);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

void oled_draw_rect(oled_handle_t dev, int x, int y, int w, int h, bool on)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    oled_draw_hline(dev, x, y, w, on);
    oled_draw_hline(dev, x, y + h - 1, w, on);
    oled_draw_vline(dev, x, y, h, on);
    oled_draw_vline(dev, x + w - 1, y, h, on);
}

void oled_fill_rect(oled_handle_t dev, int x, int y, int w, int h, bool on)
{
    for (int row = 0; row < h; row++) {
        oled_draw_hline(dev, x, y + row, w, on);
    }
}

void oled_draw_circle(oled_handle_t dev, int cx, int cy, int r, bool on)
{
    int x = r;
    int y = 0;
    int err = 1 - r;

    while (x >= y) {
        oled_draw_pixel(dev, cx + x, cy + y, on);
        oled_draw_pixel(dev, cx + y, cy + x, on);
        oled_draw_pixel(dev, cx - y, cy + x, on);
        oled_draw_pixel(dev, cx - x, cy + y, on);
        oled_draw_pixel(dev, cx - x, cy - y, on);
        oled_draw_pixel(dev, cx - y, cy - x, on);
        oled_draw_pixel(dev, cx + y, cy - x, on);
        oled_draw_pixel(dev, cx + x, cy - y, on);
        y++;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            x--;
            err += 2 * (y - x) + 1;
        }
    }
}

void oled_fill_circle(oled_handle_t dev, int cx, int cy, int r, bool on)
{
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy <= r * r) {
                oled_draw_pixel(dev, cx + dx, cy + dy, on);
            }
        }
    }
}

void oled_draw_char(oled_handle_t dev, int x, int y, char c, bool on)
{
    if (!dev) {
        return;
    }
    if (c < 0x20 || c > 0x7E) {
        c = '?';
    }
    const uint8_t *glyph = s_font5x7[(int)c - 0x20];
    for (int col = 0; col < 5; col++) {
        uint8_t bits = glyph[col];
        for (int row = 0; row < 7; row++) {
            if (bits & (1U << row)) {
                oled_draw_pixel(dev, x + col, y + row, on);
            }
        }
    }
}

void oled_draw_str(oled_handle_t dev, int x, int y, const char *str, bool on)
{
    if (!dev || !str) {
        return;
    }
    int cur_x = x;
    while (*str) {
        oled_draw_char(dev, cur_x, y, *str, on);
        cur_x += 6;
        str++;
    }
}
