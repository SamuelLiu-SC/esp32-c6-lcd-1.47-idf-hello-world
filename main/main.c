#include <stdbool.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_dev.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"

// ---------------- Board/panel configuration ----------------
// Waveshare ESP32-C6-LCD-1.47 official pin mapping.
#define LCD_HOST SPI2_HOST
#define LCD_PIN_NUM_SCLK 7
#define LCD_PIN_NUM_MOSI 6
#define LCD_PIN_NUM_MISO 5
#define LCD_PIN_NUM_CS 14
#define LCD_PIN_NUM_DC 15
#define LCD_PIN_NUM_RST 21
#define LCD_PIN_NUM_BK_LIGHT 22

// Native panel geometry (portrait): 172x320 with X offset.
#define LCD_NATIVE_H_RES 172
#define LCD_NATIVE_V_RES 320
#define LCD_X_OFFSET 34
#define LCD_Y_OFFSET 0

// Start conservatively; many boards are stable at 20MHz during bring-up.
#define LCD_PIXEL_CLOCK_HZ (20 * 1000 * 1000)

// Some boards wire backlight as active-low. Set to 0 if your panel stays dark.
#define LCD_BK_LIGHT_ON_LEVEL 1

// Rotation controls for 172x320 portrait on Waveshare ESP32-C6-LCD-1.47.
#define LCD_SWAP_XY true
#define LCD_MIRROR_X false
#define LCD_MIRROR_Y true

// ST7789 offsets are defined in native portrait space; remap when axes are swapped.
#define LCD_GAP_X (LCD_SWAP_XY ? LCD_Y_OFFSET : LCD_X_OFFSET)
#define LCD_GAP_Y (LCD_SWAP_XY ? LCD_X_OFFSET : LCD_Y_OFFSET)

// Effective draw geometry after rotation setup.
#define LCD_DRAW_H_RES (LCD_SWAP_XY ? LCD_NATIVE_V_RES : LCD_NATIVE_H_RES)
#define LCD_DRAW_V_RES (LCD_SWAP_XY ? LCD_NATIVE_H_RES : LCD_NATIVE_V_RES)

// Color inversion varies by panel batch; set true if colors look washed/inverted.
#define LCD_INVERT_COLOR true

static const char *TAG = "lcd_hello";

static void panel_io_tx(esp_lcd_panel_io_handle_t io, int cmd, const uint8_t *data, size_t len)
{
    ESP_ERROR_CHECK(esp_lcd_panel_io_tx_param(io, cmd, data, len));
}

static void st7789_waveshare_init(esp_lcd_panel_io_handle_t io)
{
    // Vendor sequence used by Waveshare's official ESP32-C6-LCD-1.47 demo.
    static const uint8_t cmd_b0[] = {0x00, 0xE8};
    static const uint8_t cmd_b2[] = {0x0C, 0x0C, 0x00, 0x33, 0x33};
    static const uint8_t cmd_d0[] = {0xA4, 0xA1};
    static const uint8_t cmd_e0[] = {0xF0, 0x00, 0x04, 0x04, 0x04, 0x05, 0x29, 0x33, 0x3E, 0x38, 0x12, 0x12, 0x28, 0x30};
    static const uint8_t cmd_e1[] = {0xF0, 0x07, 0x0A, 0x0D, 0x0B, 0x07, 0x28, 0x33, 0x3E, 0x36, 0x14, 0x14, 0x29, 0x32};
    // 0x70 is the portrait MADCTL setting used by Waveshare's vertical mode.
    static const uint8_t cmd_36[] = {0x70};
    static const uint8_t cmd_3a[] = {0x05};
    static const uint8_t cmd_b7[] = {0x35};
    static const uint8_t cmd_bb[] = {0x35};
    static const uint8_t cmd_c0[] = {0x2C};
    static const uint8_t cmd_c2[] = {0x01};
    static const uint8_t cmd_c3[] = {0x13};
    static const uint8_t cmd_c4[] = {0x20};
    static const uint8_t cmd_c6[] = {0x0F};
    static const uint8_t cmd_d6[] = {0xA1};

    panel_io_tx(io, 0x36, cmd_36, sizeof(cmd_36));
    panel_io_tx(io, 0x3A, cmd_3a, sizeof(cmd_3a));
    panel_io_tx(io, 0xB0, cmd_b0, sizeof(cmd_b0));
    panel_io_tx(io, 0xB2, cmd_b2, sizeof(cmd_b2));
    panel_io_tx(io, 0xB7, cmd_b7, sizeof(cmd_b7));
    panel_io_tx(io, 0xBB, cmd_bb, sizeof(cmd_bb));
    panel_io_tx(io, 0xC0, cmd_c0, sizeof(cmd_c0));
    panel_io_tx(io, 0xC2, cmd_c2, sizeof(cmd_c2));
    panel_io_tx(io, 0xC3, cmd_c3, sizeof(cmd_c3));
    panel_io_tx(io, 0xC4, cmd_c4, sizeof(cmd_c4));
    panel_io_tx(io, 0xC6, cmd_c6, sizeof(cmd_c6));
    panel_io_tx(io, 0xD0, cmd_d0, sizeof(cmd_d0));
    panel_io_tx(io, 0xD6, cmd_d6, sizeof(cmd_d6));
    panel_io_tx(io, 0xE0, cmd_e0, sizeof(cmd_e0));
    panel_io_tx(io, 0xE1, cmd_e1, sizeof(cmd_e1));
    panel_io_tx(io, 0x21, NULL, 0); // Inversion ON
    panel_io_tx(io, 0x29, NULL, 0); // Display ON
}

typedef struct {
    char c;
    uint8_t rows[7];
} glyph5x7_t;

static const glyph5x7_t g_font[] = {
    {' ', {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {'H', {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
    {'W', {0x11, 0x11, 0x15, 0x15, 0x15, 0x1B, 0x11}},
    {'d', {0x01, 0x01, 0x0D, 0x13, 0x11, 0x13, 0x0D}},
    {'e', {0x00, 0x00, 0x0E, 0x11, 0x1F, 0x10, 0x0F}},
    {'l', {0x06, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'o', {0x00, 0x00, 0x0E, 0x11, 0x11, 0x11, 0x0E}},
    {'r', {0x00, 0x00, 0x0D, 0x13, 0x10, 0x10, 0x10}},
};

static const uint8_t *find_glyph_rows(char c)
{
    for (size_t i = 0; i < sizeof(g_font) / sizeof(g_font[0]); i++) {
        if (g_font[i].c == c) {
            return g_font[i].rows;
        }
    }
    return g_font[0].rows;
}

static inline uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static void fill_screen_color(esp_lcd_panel_handle_t panel, uint16_t color)
{
    uint16_t *buf = heap_caps_malloc((size_t)LCD_DRAW_H_RES * 20 * sizeof(uint16_t), MALLOC_CAP_INTERNAL);
    ESP_ERROR_CHECK(buf ? ESP_OK : ESP_ERR_NO_MEM);

    for (int i = 0; i < LCD_DRAW_H_RES * 20; i++) {
        buf[i] = color;
    }

    for (int y = 0; y < LCD_DRAW_V_RES; y += 20) {
        const int h = (y + 20 <= LCD_DRAW_V_RES) ? 20 : (LCD_DRAW_V_RES - y);
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel, 0, y, LCD_DRAW_H_RES, y + h, buf));
    }

    free(buf);
}

static void draw_text_5x7(
    esp_lcd_panel_handle_t panel,
    int x,
    int y,
    const char *text,
    uint16_t fg,
    uint16_t bg,
    int scale_x,
    int scale_y,
    int char_gap_px)
{
    const int glyph_w = 5;
    const int glyph_h = 7;
    const int cell_w = glyph_w * scale_x + char_gap_px;
    const int cell_h = glyph_h * scale_y;
    const size_t text_len = strlen(text);

    if (text_len == 0) {
        return;
    }

    const int area_w = (int)text_len * glyph_w * scale_x + ((int)text_len - 1) * char_gap_px;
    uint16_t *line_buf = heap_caps_malloc((size_t)area_w * sizeof(uint16_t), MALLOC_CAP_INTERNAL);
    if (!line_buf) {
        ESP_LOGE(TAG, "Failed to allocate line buffer");
        return;
    }

    for (int row = 0; row < cell_h; row++) {
        memset(line_buf, 0, (size_t)area_w * sizeof(uint16_t));
        const int glyph_row = row / scale_y;

        for (size_t ch = 0; ch < text_len; ch++) {
            const uint8_t *rows = find_glyph_rows(text[ch]);
            const uint8_t bits = rows[glyph_row];

            for (int col = 0; col < glyph_w; col++) {
                const bool pixel_on = (bits & (1U << (glyph_w - 1 - col))) != 0;
                const uint16_t color = pixel_on ? fg : bg;
                const int x0 = (int)ch * cell_w + col * scale_x;
                for (int sx = 0; sx < scale_x; sx++) {
                    line_buf[x0 + sx] = color;
                }
            }

            if (ch + 1 < text_len) {
                const int spacing_x = (int)ch * cell_w + glyph_w * scale_x;
                for (int sx = 0; sx < char_gap_px; sx++) {
                    line_buf[spacing_x + sx] = bg;
                }
            }
        }

        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel, x, y + row, x + area_w, y + row + 1, line_buf));
    }

    free(line_buf);
}

static int fit_scale_axis(int available, int units, int max_scale)
{
    int s = available / units;
    if (s < 1) {
        s = 1;
    }
    if (s > max_scale) {
        s = max_scale;
    }
    return s;
}

void app_main(void)
{
    ESP_LOGI(TAG, "LCD pins: SCLK=%d MOSI=%d CS=%d DC=%d RST=%d BL=%d", LCD_PIN_NUM_SCLK, LCD_PIN_NUM_MOSI,
             LCD_PIN_NUM_CS, LCD_PIN_NUM_DC, LCD_PIN_NUM_RST, LCD_PIN_NUM_BK_LIGHT);
    ESP_LOGI(TAG, "Initialize SPI bus");
    const spi_bus_config_t buscfg = {
        .sclk_io_num = LCD_PIN_NUM_SCLK,
        .mosi_io_num = LCD_PIN_NUM_MOSI,
        .miso_io_num = LCD_PIN_NUM_MISO,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = LCD_DRAW_H_RES * 40 * sizeof(uint16_t),
    };
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &buscfg, SPI_DMA_CH_AUTO));

    ESP_LOGI(TAG, "Install panel IO");
    const esp_lcd_panel_io_spi_config_t io_config = {
        .dc_gpio_num = LCD_PIN_NUM_DC,
        .cs_gpio_num = LCD_PIN_NUM_CS,
        .pclk_hz = LCD_PIXEL_CLOCK_HZ,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .spi_mode = 0,
        .trans_queue_depth = 10,
    };

    esp_lcd_panel_io_handle_t io_handle = NULL;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_config, &io_handle));

    ESP_LOGI(TAG, "Install ST7789 panel driver");
    const esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = LCD_PIN_NUM_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };

    esp_lcd_panel_handle_t panel_handle = NULL;
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io_handle, &panel_config, &panel_handle));

    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel_handle));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel_handle));
    st7789_waveshare_init(io_handle);
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel_handle, LCD_INVERT_COLOR));
    ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(panel_handle, LCD_SWAP_XY));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel_handle, LCD_MIRROR_X, LCD_MIRROR_Y));
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(panel_handle, LCD_GAP_X, LCD_GAP_Y));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel_handle, true));

    gpio_config_t bk_gpio_config = {
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = 1ULL << LCD_PIN_NUM_BK_LIGHT,
    };
    ESP_ERROR_CHECK(gpio_config(&bk_gpio_config));
    ESP_ERROR_CHECK(gpio_set_level(LCD_PIN_NUM_BK_LIGHT, LCD_BK_LIGHT_ON_LEVEL));

    // Give panel/backlight a moment before first draw.
    vTaskDelay(pdMS_TO_TICKS(100));

    const uint16_t black = rgb565(0, 0, 0);
    const uint16_t white = rgb565(255, 255, 255);
    const uint16_t red = rgb565(255, 0, 0);
    const uint16_t green = rgb565(0, 255, 0);
    const uint16_t blue = rgb565(0, 0, 255);

    // Quick bring-up pattern: if these colors are visible, transport + panel init is good.
    fill_screen_color(panel_handle, red);
    vTaskDelay(pdMS_TO_TICKS(250));
    fill_screen_color(panel_handle, green);
    vTaskDelay(pdMS_TO_TICKS(250));
    fill_screen_color(panel_handle, blue);
    vTaskDelay(pdMS_TO_TICKS(250));
    fill_screen_color(panel_handle, black);

    const char *line1 = "Hello";
    const char *line2 = "World";
    const int margin = 10;
    const int len1 = (int)strlen(line1);
    const int len2 = (int)strlen(line2);
    const int max_len = (len1 > len2) ? len1 : len2;
    const int avail_w = LCD_DRAW_H_RES - margin * 2;
    const int avail_h = LCD_DRAW_V_RES - margin * 2;

    // Use a uniform scale for cleaner typography (no stretched characters).
    const int scale_w = fit_scale_axis(avail_w, max_len * 6, 12);
    const int scale_h = fit_scale_axis(avail_h, 2 * 8 + 2, 12);
    const int scale = (scale_w < scale_h) ? scale_w : scale_h;
    const int scale_x = scale;
    const int scale_y = scale;
    const int char_gap_px = (scale >= 3) ? (scale / 2) : 1;
    const int line_gap = (scale >= 3) ? scale : 2;

    const int line_h = 7 * scale_y;
    const int block_h = line_h * 2 + line_gap;
    const int y0 = (LCD_DRAW_V_RES - block_h) / 2;

    const int w1 = len1 * 5 * scale_x + (len1 - 1) * char_gap_px;
    const int w2 = len2 * 5 * scale_x + (len2 - 1) * char_gap_px;
    const int x1 = (LCD_DRAW_H_RES - w1) / 2;
    const int x2 = (LCD_DRAW_H_RES - w2) / 2;

    draw_text_5x7(panel_handle, x1, y0, line1, white, black, scale_x, scale_y, char_gap_px);
    draw_text_5x7(panel_handle, x2, y0 + line_h + line_gap, line2, white, black, scale_x, scale_y, char_gap_px);
    ESP_LOGI(TAG, "Displayed two-line text: '%s' / '%s' at scale_x=%d scale_y=%d gap=%d", line1, line2, scale_x,
             scale_y, char_gap_px);

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}