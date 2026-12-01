#pragma once

#include "driver/gpio.h"
#include "driver/uart.h"

/*
 * Hardware pin definitions for ESP32-C3FH4 + 0.42" OLED board
 * Derived from esp32c3-demo/docs/ESP32C3 OLED原理图.pdf
 */

/* 0.42" 72x40 Monochrome OLED (SSD1306, I2C) */
#define BOARD_OLED_I2C_PORT      0
#define BOARD_OLED_SDA_GPIO      GPIO_NUM_5
#define BOARD_OLED_SCL_GPIO      GPIO_NUM_6
#define BOARD_OLED_I2C_ADDR      0x3C
#define BOARD_OLED_I2C_FREQ_HZ   400000
#define BOARD_OLED_WIDTH         72
#define BOARD_OLED_HEIGHT        40
#define BOARD_OLED_COL_OFFSET    28

/* Blue User LED (LED2): Active Low */
#define BOARD_LED_GPIO           GPIO_NUM_8
#define BOARD_LED_ACTIVE_LEVEL   0

/* BOOT / User Button (RST2): Active Low */
#define BOARD_BTN_GPIO           GPIO_NUM_9
#define BOARD_BTN_ACTIVE_LEVEL   0

/* PPPoS UART1 (defaults: TX=GPIO3, RX=GPIO4 on JP1, silent at boot) */
#define BOARD_PPP_UART_PORT      UART_NUM_1
