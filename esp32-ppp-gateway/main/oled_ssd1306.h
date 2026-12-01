#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/gpio.h"

#ifdef __cplusplus
extern "C" {
#endif

#define OLED_WIDTH   72
#define OLED_HEIGHT  40

typedef struct oled_dev *oled_handle_t;

typedef struct {
    int i2c_port;
    gpio_num_t sda_gpio;
    gpio_num_t scl_gpio;
    uint8_t i2c_addr;
    uint32_t clk_speed_hz;
} oled_config_t;

esp_err_t oled_init(const oled_config_t *cfg, oled_handle_t *out_handle);
esp_err_t oled_deinit(oled_handle_t dev);

esp_err_t oled_refresh(oled_handle_t dev);
esp_err_t oled_set_power(oled_handle_t dev, bool on);
esp_err_t oled_set_invert(oled_handle_t dev, bool invert);
esp_err_t oled_set_contrast(oled_handle_t dev, uint8_t contrast);

void oled_clear(oled_handle_t dev);
void oled_fill(oled_handle_t dev, bool on);
void oled_draw_pixel(oled_handle_t dev, int x, int y, bool on);
void oled_draw_hline(oled_handle_t dev, int x, int y, int w, bool on);
void oled_draw_vline(oled_handle_t dev, int x, int y, int h, bool on);
void oled_draw_line(oled_handle_t dev, int x0, int y0, int x1, int y1, bool on);
void oled_draw_rect(oled_handle_t dev, int x, int y, int w, int h, bool on);
void oled_fill_rect(oled_handle_t dev, int x, int y, int w, int h, bool on);
void oled_draw_circle(oled_handle_t dev, int cx, int cy, int r, bool on);
void oled_fill_circle(oled_handle_t dev, int cx, int cy, int r, bool on);
void oled_draw_char(oled_handle_t dev, int x, int y, char c, bool on);
void oled_draw_str(oled_handle_t dev, int x, int y, const char *str, bool on);

#ifdef __cplusplus
}
#endif
