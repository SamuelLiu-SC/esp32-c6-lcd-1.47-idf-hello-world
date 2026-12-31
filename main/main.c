#include <stdbool.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include <sys/time.h>
#include <math.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "driver/gpio.h"
#include "driver/spi_master.h"

#include "esp_check.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_heap_caps.h"

#include "esp_lcd_panel_dev.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"

#include "esp_log.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_wifi.h"

#include "nvs_flash.h"
#include "config.h"

// ============================================================
// CONFIGURATION
// ============================================================

#define TZ_INFO "GMT0BST,M3.5.0/1,M10.5.0"

#define LCD_HOST SPI2_HOST

#define LCD_PIN_NUM_SCLK 7
#define LCD_PIN_NUM_MOSI 6
#define LCD_PIN_NUM_MISO 5
#define LCD_PIN_NUM_CS 14
#define LCD_PIN_NUM_DC 15
#define LCD_PIN_NUM_RST 21
#define LCD_PIN_NUM_BK_LIGHT 22

#define LCD_NATIVE_H_RES 172
#define LCD_NATIVE_V_RES 320

#define LCD_X_OFFSET 34
#define LCD_Y_OFFSET 0

#define LCD_PIXEL_CLOCK_HZ (20 * 1000 * 1000)
#define LCD_BK_LIGHT_ON_LEVEL 1

// Preserve original orientation
#define LCD_SWAP_XY true
#define LCD_MIRROR_X false
#define LCD_MIRROR_Y false

#define LCD_GAP_X (LCD_SWAP_XY ? LCD_Y_OFFSET : LCD_X_OFFSET)
#define LCD_GAP_Y (LCD_SWAP_XY ? LCD_X_OFFSET : LCD_Y_OFFSET)

#define LCD_DRAW_H_RES \
    (LCD_SWAP_XY ? LCD_NATIVE_V_RES : LCD_NATIVE_H_RES)

#define LCD_DRAW_V_RES \
    (LCD_SWAP_XY ? LCD_NATIVE_H_RES : LCD_NATIVE_V_RES)

#define LCD_INVERT_COLOR true

#define SCREEN_W LCD_DRAW_H_RES
#define SCREEN_H LCD_DRAW_V_RES

#define LEFT_W 160

#define FRAME_DELAY_MS 40
#define PARTICLE_COUNT 85

#define PI_F 3.14159265358979323846f
#define TWO_PI_F 6.28318530717958647692f

static const char *TAG = "lcd_wifi_clock";

static char s_ip_str[32] = "Connecting...";

// ============================================================
// FRAMEBUFFER
// ============================================================

static uint16_t *framebuffer = NULL;

// RGB565 colours
static uint16_t C_BG;
static uint16_t C_WHITE;
static uint16_t C_CYAN;
static uint16_t C_ORANGE;
static uint16_t C_YELLOW;
static uint16_t C_GREEN;
static uint16_t C_MAGENTA;
static uint16_t C_PURPLE;
static uint16_t C_BLUE;
static uint16_t C_DIM;
static uint16_t C_ICE;

// ============================================================
// COLOUR FUNCTIONS
// ============================================================

static inline uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return ((r & 0xF8) << 8) |
           ((g & 0xFC) << 3) |
           (b >> 3);
}

static uint16_t hsv565(float h, float s, float v)
{
    h = h - floorf(h);

    float r = 0;
    float g = 0;
    float b = 0;

    float i = floorf(h * 6.0f);
    float f = h * 6.0f - i;

    float p = v * (1.0f - s);
    float q = v * (1.0f - f * s);
    float t = v * (1.0f - (1.0f - f) * s);

    switch ((int)i % 6) {
        case 0: r = v; g = t; b = p; break;
        case 1: r = q; g = v; b = p; break;
        case 2: r = p; g = v; b = t; break;
        case 3: r = p; g = q; b = v; break;
        case 4: r = t; g = p; b = v; break;
        default: r = v; g = p; b = q; break;
    }

    return rgb565(
        (uint8_t)(r * 255),
        (uint8_t)(g * 255),
        (uint8_t)(b * 255)
    );
}

// ============================================================
// FRAMEBUFFER DRAWING
// ============================================================

static inline void put_pixel(int x, int y, uint16_t color)
{
    if (x < 0 || x >= SCREEN_W ||
        y < 0 || y >= SCREEN_H)
        return;

    framebuffer[y * SCREEN_W + x] = color;
}

static void fill_rect(
    int x0, int y0,
    int x1, int y1,
    uint16_t color)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;

    if (x1 > SCREEN_W) x1 = SCREEN_W;
    if (y1 > SCREEN_H) y1 = SCREEN_H;

    if (x1 <= x0 || y1 <= y0)
        return;

    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            framebuffer[y * SCREEN_W + x] = color;
        }
    }
}

static void draw_line(
    int x0, int y0,
    int x1, int y1,
    uint16_t color)
{
    int dx = abs(x1 - x0);
    int sx = x0 < x1 ? 1 : -1;

    int dy = -abs(y1 - y0);
    int sy = y0 < y1 ? 1 : -1;

    int err = dx + dy;

    while (1) {
        put_pixel(x0, y0, color);

        if (x0 == x1 && y0 == y1)
            break;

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

static void fill_circle(
    int cx,
    int cy,
    int radius,
    uint16_t color)
{
    for (int y = -radius; y <= radius; y++) {
        for (int x = -radius; x <= radius; x++) {
            if (x * x + y * y <= radius * radius) {
                put_pixel(cx + x, cy + y, color);
            }
        }
    }
}

// ============================================================
// FONT
// ============================================================

typedef struct {
    char c;
    uint8_t rows[7];
} glyph5x7_t;

static const glyph5x7_t g_font[] = {
    {' ', {0,0,0,0,0,0,0}},
    {'.', {0,0,0,0,0,6,6}},
    {'-', {0,0,0,31,0,0,0}},
    {':', {0,6,6,0,6,6,0}},
    {'/', {1,2,2,4,8,8,16}},
    {'%', {17,2,4,4,8,16,17}},

    {'0', {14,17,19,21,25,17,14}},
    {'1', {4,12,4,4,4,4,14}},
    {'2', {14,17,1,2,4,8,31}},
    {'3', {31,2,4,2,1,17,14}},
    {'4', {2,6,10,18,31,2,2}},
    {'5', {31,16,30,1,1,17,14}},
    {'6', {6,8,16,30,17,17,14}},
    {'7', {31,1,2,4,8,8,8}},
    {'8', {14,17,17,14,17,17,14}},
    {'9', {14,17,17,15,1,2,12}},

    {'A', {14,17,17,31,17,17,17}},
    {'B', {30,17,17,30,17,17,30}},
    {'C', {14,17,16,16,16,17,14}},
    {'D', {28,18,17,17,17,18,28}},
    {'E', {31,16,16,30,16,16,31}},
    {'F', {31,16,16,30,16,16,16}},
    {'G', {14,17,16,23,17,17,15}},
    {'H', {17,17,17,31,17,17,17}},
    {'I', {14,4,4,4,4,4,14}},
    {'J', {7,2,2,2,18,18,12}},
    {'K', {17,18,20,24,20,18,17}},
    {'L', {16,16,16,16,16,16,31}},
    {'M', {17,27,21,21,17,17,17}},
    {'N', {17,25,21,19,17,17,17}},
    {'O', {14,17,17,17,17,17,14}},
    {'P', {30,17,17,30,16,16,16}},
    {'Q', {14,17,17,17,21,18,13}},
    {'R', {30,17,17,30,20,18,17}},
    {'S', {15,16,16,14,1,1,30}},
    {'T', {31,4,4,4,4,4,4}},
    {'U', {17,17,17,17,17,17,14}},
    {'V', {17,17,17,17,17,10,4}},
    {'W', {17,17,17,21,21,21,10}},
    {'X', {17,17,10,4,10,17,17}},
    {'Y', {17,17,10,4,4,4,4}},
    {'Z', {31,1,2,4,8,16,31}},
};

static const uint8_t *find_glyph(char c)
{
    if (c >= 'a' && c <= 'z')
        c -= 32;

    for (size_t i = 0;
         i < sizeof(g_font) / sizeof(g_font[0]);
         i++) {

        if (g_font[i].c == c)
            return g_font[i].rows;
    }

    return g_font[0].rows;
}

static void draw_char(
    int x,
    int y,
    char c,
    uint16_t color,
    int scale)
{
    const uint8_t *rows = find_glyph(c);

    for (int row = 0; row < 7; row++) {
        for (int col = 0; col < 5; col++) {

            if (rows[row] & (1 << (4 - col))) {

                fill_rect(
                    x + col * scale,
                    y + row * scale,
                    x + (col + 1) * scale,
                    y + (row + 1) * scale,
                    color
                );
            }
        }
    }
}

static void draw_text(
    int x,
    int y,
    const char *text,
    uint16_t color,
    int scale)
{
    while (*text) {
        draw_char(x, y, *text, color, scale);
        x += 6 * scale;
        text++;
    }
}

static void draw_text_centered(
    int center_x,
    int y,
    const char *text,
    uint16_t color,
    int scale)
{
    int width = strlen(text) * 6 * scale;

    draw_text(
        center_x - width / 2,
        y,
        text,
        color,
        scale
    );
}

// ============================================================
// WIFI
// ============================================================

static void wifi_event_handler(
    void *arg,
    esp_event_base_t event_base,
    int32_t event_id,
    void *event_data)
{
    if (event_base == WIFI_EVENT &&
        event_id == WIFI_EVENT_STA_START) {

        esp_wifi_connect();

    } else if (event_base == WIFI_EVENT &&
               event_id == WIFI_EVENT_STA_DISCONNECTED) {

        snprintf(
            s_ip_str,
            sizeof(s_ip_str),
            "Reconnecting..."
        );

        esp_wifi_connect();

    } else if (event_base == IP_EVENT &&
               event_id == IP_EVENT_STA_GOT_IP) {

        ip_event_got_ip_t *event =
            (ip_event_got_ip_t *)event_data;

        snprintf(
            s_ip_str,
            sizeof(s_ip_str),
            IPSTR,
            IP2STR(&event->ip_info.ip)
        );

        ESP_LOGI(TAG, "Got %s", s_ip_str);
    }
}

static void init_wifi_and_sntp(void)
{
    esp_err_t ret = nvs_flash_init();

    if (ret == ESP_ERR_NVS_NO_FREE_PAGES ||
        ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {

        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }

    ESP_ERROR_CHECK(ret);

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();

    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(
        esp_event_handler_instance_register(
            WIFI_EVENT,
            ESP_EVENT_ANY_ID,
            &wifi_event_handler,
            NULL,
            NULL
        )
    );

    ESP_ERROR_CHECK(
        esp_event_handler_instance_register(
            IP_EVENT,
            IP_EVENT_STA_GOT_IP,
            &wifi_event_handler,
            NULL,
            NULL
        )
    );

    wifi_config_t wifi_config = {
        .sta = {
            .ssid = WIFI_SSID,
            .password = WIFI_PASS,
        },
    };

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));

    ESP_ERROR_CHECK(
        esp_wifi_set_config(WIFI_IF_STA, &wifi_config)
    );

    ESP_ERROR_CHECK(esp_wifi_start());

    setenv("TZ", TZ_INFO, 1);
    tzset();

    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_init();
}

// ============================================================
// LCD INITIALISATION
// ============================================================

static void panel_io_tx(
    esp_lcd_panel_io_handle_t io,
    int cmd,
    const uint8_t *data,
    size_t len)
{
    ESP_ERROR_CHECK(
        esp_lcd_panel_io_tx_param(io, cmd, data, len)
    );
}

static void st7789_waveshare_init(
    esp_lcd_panel_io_handle_t io)
{
    static const uint8_t cmd_b0[] = {0x00, 0xE8};
    static const uint8_t cmd_b2[] = {0x0C, 0x0C, 0x00, 0x33, 0x33};
    static const uint8_t cmd_d0[] = {0xA4, 0xA1};

    static const uint8_t cmd_e0[] = {
        0xF0, 0x00, 0x04, 0x04, 0x04, 0x05, 0x29,
        0x33, 0x3E, 0x38, 0x12, 0x12, 0x28, 0x30
    };

    static const uint8_t cmd_e1[] = {
        0xF0, 0x07, 0x0A, 0x0D, 0x0B, 0x07, 0x28,
        0x33, 0x3E, 0x36, 0x14, 0x14, 0x29, 0x32
    };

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

    panel_io_tx(io, 0x21, NULL, 0);
    panel_io_tx(io, 0x29, NULL, 0);
}

// ============================================================
// INITIAL TIME
// ============================================================

static void init_initial_time(void)
{
    struct tm tm_init = {
        .tm_year = 2026 - 1900,
        .tm_mon = 12 - 1,
        .tm_mday = 30,
        .tm_hour = 20,
        .tm_min = 55,
        .tm_sec = 0,
        .tm_isdst = -1,
    };

    time_t t = mktime(&tm_init);

    struct timeval now = {
        .tv_sec = t,
        .tv_usec = 0
    };

    settimeofday(&now, NULL);
}

// ============================================================
// PARTICLE SYSTEM
// ============================================================

typedef struct {
    float angle;
    float radius;
    float speed;
    float phase;
    float hue;
} particle_t;

static particle_t particles[PARTICLE_COUNT];

static void init_particles(void)
{
    for (int i = 0; i < PARTICLE_COUNT; i++) {

        particles[i].angle =
            ((float)rand() / RAND_MAX) * TWO_PI_F;

        particles[i].radius =
            8.0f + ((float)rand() / RAND_MAX) * 67.0f;

        particles[i].speed =
            0.15f + ((float)rand() / RAND_MAX) * 0.65f;

        particles[i].phase =
            ((float)rand() / RAND_MAX) * TWO_PI_F;

        particles[i].hue =
            (float)rand() / RAND_MAX;
    }
}

// ============================================================
// LEFT PANEL
// ============================================================

static void draw_clock_panel(void)
{
    time_t now;
    struct tm timeinfo;

    time(&now);
    localtime_r(&now, &timeinfo);

    char time_str[16];
    char date_str[20];

    strftime(
        time_str,
        sizeof(time_str),
        "%H:%M:%S",
        &timeinfo
    );

    strftime(
        date_str,
        sizeof(date_str),
        "%d-%m-%Y",
        &timeinfo
    );

    // Background
    fill_rect(0, 0, LEFT_W, SCREEN_H, C_BG);

    // Decorative top line
    // fill_rect(8, 8, 152, 10, C_CYAN);

    // // Header
    // draw_text_centered(
    //     80,
    //     19,
    //     "TIME",
    //     C_CYAN,
    //     2
    // );

    // Main clock
    // 8 characters * 6 * 3 = 144 pixels
    draw_text_centered(
        80,
        49,
        time_str,
        C_WHITE,
        3
    );

    // Blinking colon effect
    if (timeinfo.tm_sec % 2 == 0) {

        // Highlight the two colon positions
        draw_char(80 - 72 + 2 * 18,
                  49, ':', C_ORANGE, 3);

        draw_char(80 - 72 + 5 * 18,
                  49, ':', C_ORANGE, 3);
    }

    // Separator
    // fill_rect(12, 78, 148, 80, C_DIM);

    // Date heading
    // draw_text_centered(
    //     80,
    //     90,
    //     "DATE",
    //     C_MAGENTA,
    //     2
    // );

    // Date
    // 10 chars * 6 * 2 = 120 pixels
    draw_text_centered(
        80,
        100,
        date_str,
        C_YELLOW,
        2
    );

    // Bottom IP status
    // fill_rect(5, 143, 155, 145, C_DIM);

    // Scale 1 keeps long IP addresses inside 160px
    draw_text_centered(
        80,
        152,
        s_ip_str,
        C_ICE,
        1
    );

    // Vertical divider
    // fill_rect(158, 0, 160, SCREEN_H, C_PURPLE);
}


// ============================================================
// 3D CLOCK PROJECTION
// ============================================================

typedef struct {
    float x;
    float y;
    float z;
} vec3_t;

typedef struct {
    int x;
    int y;
} point2d_t;



static point2d_t project3d(
    float x,
    float y,
    float z,
    float rotX,
    float rotY)
{
    // Rotate around X axis
    float cosX = cosf(rotX);
    float sinX = sinf(rotX);

    float y1 = y * cosX - z * sinX;
    float z1 = y * sinX + z * cosX;

    // Rotate around Y axis
    float cosY = cosf(rotY);
    float sinY = sinf(rotY);

    float x2 = x * cosY + z1 * sinY;
    float y2 = y1;
    float z2 = -x * sinY + z1 * cosY;

    // Orthographic projection
    // No perspective scaling, so the clock stays within bounds
    point2d_t p;

    p.x = 240 + (int)roundf(x2);
    p.y = 86  + (int)roundf(y2);

    return p;
}

// Draw a line in 3D space
static void draw_line3d(
    float x0, float y0, float z0,
    float x1, float y1, float z1,
    float rotX,
    float rotY,
    uint16_t color)
{
    point2d_t a = project3d(
        x0, y0, z0, rotX, rotY
    );

    point2d_t b = project3d(
        x1, y1, z1, rotX, rotY
    );

    draw_line(
        a.x, a.y,
        b.x, b.y,
        color
    );
}


// ============================================================
// CLEAR 3D ROTATING ANALOGUE CLOCK
// ============================================================

static void draw_3d_clock(float t)
{
    const int cx = 240;
    const int cy = 86;

    const float radius = 54.0f;

    // Clear right panel
    fill_rect(
        160, 0,
        SCREEN_W, SCREEN_H,
        C_BG
    );

    // --------------------------------------------------------
    // Gentle 3D rotation
    // --------------------------------------------------------

float rotY = sinf(t * 0.35f) * 0.55f *2.0f;
float rotX = sinf(t * 0.23f) * 0.25f *2.0f;    

    // --------------------------------------------------------
    // Actual UK local time
    // --------------------------------------------------------

    struct timeval tv;
    gettimeofday(&tv, NULL);

    struct tm timeinfo;
    localtime_r(&tv.tv_sec, &timeinfo);

    float seconds =
        timeinfo.tm_sec +
        tv.tv_usec / 1000000.0f;

    float minutes =
        timeinfo.tm_min + seconds / 60.0f;

    float hours =
        (timeinfo.tm_hour % 12) +
        minutes / 60.0f;

    float secAngle =
        seconds * TWO_PI_F / 60.0f;

    float minAngle =
        minutes * TWO_PI_F / 60.0f;

    float hourAngle =
        hours * TWO_PI_F / 12.0f;

    // --------------------------------------------------------
    // Outer clock rim
    // --------------------------------------------------------

// --------------------------------------------------------
// 3D CLOCK RIM WITH VISIBLE DEPTH
// --------------------------------------------------------

const int segments = 120;

const float thickness = 12.0f;

for (int i = 0; i < segments; i++) {

    float a0 = i * TWO_PI_F / segments;
    float a1 = (i + 1) * TWO_PI_F / segments;

    float x0 = sinf(a0) * radius;
    float y0 = -cosf(a0) * radius;

    float x1 = sinf(a1) * radius;
    float y1 = -cosf(a1) * radius;

    // Rear rim
    draw_line3d(
        x0, y0, -thickness,
        x1, y1, -thickness,
        rotX, rotY,
        C_BLUE
    );

    // Side connections
    if (i % 6 == 0) {

        draw_line3d(
            x0, y0, -thickness,
            x0, y0, 0,
            rotX, rotY,
            C_PURPLE
        );
    }

    // Front rim
    draw_line3d(
        x0, y0, 0,
        x1, y1, 0,
        rotX, rotY,
        C_CYAN
    );
}

    // --------------------------------------------------------
    // Hour markers
    // --------------------------------------------------------

    for (int i = 0; i < 12; i++) {

        float angle =
            i * TWO_PI_F / 12.0f;

        draw_line3d(
            sinf(angle) * 42.0f,
            -cosf(angle) * 42.0f,
            1,

            sinf(angle) * 49.0f,
            -cosf(angle) * 49.0f,
            1,

            rotX,
            rotY,
            C_YELLOW
        );
    }

    // --------------------------------------------------------
    // Thick hour hand
    // --------------------------------------------------------

    for (int offset = -2; offset <= 2; offset++) {

        draw_line3d(
            offset,
            0,
            3,

            sinf(hourAngle) * 26.0f + offset,
            -cosf(hourAngle) * 26.0f,
            3,

            rotX,
            rotY,
            C_WHITE
        );
    }

    // --------------------------------------------------------
    // Thick minute hand
    // --------------------------------------------------------

    for (int offset = -1; offset <= 1; offset++) {

        draw_line3d(
            offset,
            0,
            4,

            sinf(minAngle) * 37.0f + offset,
            -cosf(minAngle) * 37.0f,
            4,

            rotX,
            rotY,
            C_GREEN
        );
    }

    // --------------------------------------------------------
    // Bright red second hand
    // --------------------------------------------------------

    draw_line3d(
        -sinf(secAngle) * 8.0f,
        cosf(secAngle) * 8.0f,
        5,

        sinf(secAngle) * 43.0f,
        -cosf(secAngle) * 43.0f,
        5,

        rotX,
        rotY,
        rgb565(255, 40, 40)
    );

    // --------------------------------------------------------
    // Centre pivot
    // --------------------------------------------------------

    point2d_t center = project3d(
        0,
        0,
        6,
        rotX,
        rotY
    );

    fill_circle(
        center.x,
        center.y,
        4,
        C_WHITE
    );

    fill_circle(
        center.x,
        center.y,
        2,
        C_ORANGE
    );
}
// ============================================================
// MAIN
// ============================================================

void app_main(void)
{
    // Time and network
    setenv("TZ", TZ_INFO, 1);
    tzset();

    init_initial_time();
    init_wifi_and_sntp();

    // SPI bus
    const spi_bus_config_t buscfg = {
        .sclk_io_num = LCD_PIN_NUM_SCLK,
        .mosi_io_num = LCD_PIN_NUM_MOSI,
        .miso_io_num = LCD_PIN_NUM_MISO,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz =
            LCD_DRAW_H_RES * 40 * sizeof(uint16_t),
    };

    ESP_ERROR_CHECK(
        spi_bus_initialize(
            LCD_HOST,
            &buscfg,
            SPI_DMA_CH_AUTO
        )
    );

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

    ESP_ERROR_CHECK(
        esp_lcd_new_panel_io_spi(
            (esp_lcd_spi_bus_handle_t)LCD_HOST,
            &io_config,
            &io_handle
        )
    );

    const esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = LCD_PIN_NUM_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };

    esp_lcd_panel_handle_t panel_handle = NULL;

    ESP_ERROR_CHECK(
        esp_lcd_new_panel_st7789(
            io_handle,
            &panel_config,
            &panel_handle
        )
    );

    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel_handle));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel_handle));

    st7789_waveshare_init(io_handle);

    ESP_ERROR_CHECK(
        esp_lcd_panel_invert_color(
            panel_handle,
            LCD_INVERT_COLOR
        )
    );

    ESP_ERROR_CHECK(
        esp_lcd_panel_swap_xy(
            panel_handle,
            LCD_SWAP_XY
        )
    );

    ESP_ERROR_CHECK(
        esp_lcd_panel_mirror(
            panel_handle,
            LCD_MIRROR_X,
            LCD_MIRROR_Y
        )
    );

    ESP_ERROR_CHECK(
        esp_lcd_panel_set_gap(
            panel_handle,
            LCD_GAP_X,
            LCD_GAP_Y
        )
    );

    ESP_ERROR_CHECK(
        esp_lcd_panel_disp_on_off(
            panel_handle,
            true
        )
    );

    // Backlight
    gpio_config_t bk_gpio_config = {
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = 1ULL << LCD_PIN_NUM_BK_LIGHT,
    };

    ESP_ERROR_CHECK(gpio_config(&bk_gpio_config));

    ESP_ERROR_CHECK(
        gpio_set_level(
            LCD_PIN_NUM_BK_LIGHT,
            LCD_BK_LIGHT_ON_LEVEL
        )
    );

    // Allocate framebuffer
framebuffer = heap_caps_malloc(
    SCREEN_W * SCREEN_H * sizeof(uint16_t),
    MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA
);

    if (!framebuffer) {
        ESP_LOGE(TAG, "Framebuffer allocation failed");
        return;
    }

    // Colours
    C_BG      = rgb565(8, 12, 32);
    C_WHITE   = rgb565(255, 255, 255);
    C_CYAN    = rgb565(0, 235, 255);
    C_ORANGE  = rgb565(255, 165, 0);
    C_YELLOW  = rgb565(255, 235, 50);
    C_GREEN   = rgb565(50, 255, 120);
    C_MAGENTA = rgb565(255, 70, 235);
    C_PURPLE  = rgb565(170, 100, 255);
    C_BLUE    = rgb565(40, 80, 255);
    C_DIM     = rgb565(45, 65, 110);
    C_ICE     = rgb565(160, 220, 255);

    srand((unsigned int)esp_log_timestamp());

    init_particles();

    ESP_LOGI(TAG, "Starting split-screen clock and galaxy");

    // --------------------------------------------------------
    // Animation loop
    // --------------------------------------------------------

    TickType_t last_wake = xTaskGetTickCount();

    float animation_time = 0.0f;

    
    while (1) {

    // Clear framebuffer
    fill_rect(
        0, 0,
        SCREEN_W, SCREEN_H,
        C_BG
    );

    // Digital clock and date on left
    draw_clock_panel();

    // Rotating 3D analogue clock on right
    draw_3d_clock(animation_time);

    // Transfer framebuffer in 20-row strips
    #define STRIP_HEIGHT 20

    for (int y = 0; y < SCREEN_H; y += STRIP_HEIGHT) {

        int h = STRIP_HEIGHT;

        if (y + h > SCREEN_H)
            h = SCREEN_H - y;

        ESP_ERROR_CHECK(
            esp_lcd_panel_draw_bitmap(
                panel_handle,
                0,
                y,
                SCREEN_W,
                y + h,
                &framebuffer[y * SCREEN_W]
            )
        );
    }

    // Advance animation
    animation_time += FRAME_DELAY_MS / 1000.0f;

    if (animation_time > 10000.0f)
        animation_time = 0.0f;

    // Frame timing
    vTaskDelayUntil(
        &last_wake,
        pdMS_TO_TICKS(FRAME_DELAY_MS)
    );
}

}
