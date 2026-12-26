#include "lcd.h"
#include "spi.h"
#include "font8x16.h"
#include "font16x16.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdio.h>

uint8_t lcd_buf[240 * 320 * 2];  /* 153600 bytes, 240×320 RGB565 */

void lcd_write_cmd(uint8_t cmd)
{
    LCD_DC(0);
    spi2_write_data(&cmd , 1);
}

void lcd_write_data(uint8_t data)
{
    LCD_DC(1);
    spi2_write_data(&data , 1);    
}

void lcd_write_data16(uint16_t data)
{
    uint8_t databuf[2] = {0,0};
    databuf[0] = data >> 8;
    databuf[1] = data & 0xFF;
    LCD_DC(1);
    spi2_write_data(databuf , 2); 
}

void lcd_write_datan(uint8_t *data,uint16_t length)
{
    LCD_DC(1);
    spi2_write_data(data , length);
}

void lcd_hard_reset(void)
{
    LCD_RST(0);
    vTaskDelay(pdMS_TO_TICKS(100));
    LCD_RST(1);
    vTaskDelay(pdMS_TO_TICKS(100));
}

void lcd_on(void)
{
    LCD_BLK(1);
    vTaskDelay(pdMS_TO_TICKS(10));
}

void lcd_off(void)
{
    LCD_BLK(0);
    vTaskDelay(pdMS_TO_TICKS(10));
}

void lcd_init(void)
{
    spi2_init();

    gpio_config_t gpio_structure = {0};
    gpio_structure.intr_type = GPIO_INTR_DISABLE;
    gpio_structure.mode = GPIO_MODE_OUTPUT;
    gpio_structure.pin_bit_mask = 1ull << GPIO_NUM_21;
    gpio_structure.pull_down_en = GPIO_PULLDOWN_DISABLE;
    gpio_structure.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&gpio_structure);

    gpio_structure.intr_type = GPIO_INTR_DISABLE;
    gpio_structure.mode = GPIO_MODE_OUTPUT;
    gpio_structure.pin_bit_mask = 1ull << GPIO_NUM_47;
    gpio_structure.pull_down_en = GPIO_PULLDOWN_DISABLE;
    gpio_structure.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&gpio_structure);

    gpio_structure.intr_type = GPIO_INTR_DISABLE;
    gpio_structure.mode = GPIO_MODE_OUTPUT;
    gpio_structure.pin_bit_mask = 1ull << GPIO_NUM_40;
    gpio_structure.pull_down_en = GPIO_PULLDOWN_ENABLE;
    gpio_structure.pull_up_en = GPIO_PULLUP_DISABLE;
    gpio_config(&gpio_structure);

    lcd_hard_reset();
    lcd_on();
    vTaskDelay(pdMS_TO_TICKS(100));

    lcd_write_cmd(0x11);
    vTaskDelay(pdMS_TO_TICKS(120));

    lcd_write_cmd(0xB2);
    lcd_write_data(0x0C);
    lcd_write_data(0x0C);
    lcd_write_data(0x00);
    lcd_write_data(0x33);
    lcd_write_data(0x33);

    lcd_write_cmd(0x35);
    lcd_write_data(0x00);

    lcd_write_cmd(0x36);
    lcd_write_data(0x00);  /* MADCTL: RGB, top-to-bottom, left-to-right */

    lcd_write_cmd(0x3A);
    lcd_write_data(0x05);

    lcd_write_cmd(0xB7);
    lcd_write_data(0x35);

    lcd_write_cmd(0xBB);
    lcd_write_data(0x2D);

    lcd_write_cmd(0xC0);
    lcd_write_data(0x2C);

    lcd_write_cmd(0xC2);
    lcd_write_data(0x01);

    lcd_write_cmd(0xC3);
    lcd_write_data(0x15);

    lcd_write_cmd(0xC4);
    lcd_write_data(0x20);

    lcd_write_cmd(0xC6);
    lcd_write_data(0x0F);

    lcd_write_cmd(0xD0);
    lcd_write_data(0xA4);
    lcd_write_data(0xA1);

    lcd_write_cmd(0xD6);
    lcd_write_data(0xA1);

    lcd_write_cmd(0xE0);
    lcd_write_data(0x70);
    lcd_write_data(0x05);
    lcd_write_data(0x0A);
    lcd_write_data(0x0B);
    lcd_write_data(0x0A);
    lcd_write_data(0x27);
    lcd_write_data(0x2F);
    lcd_write_data(0x44);
    lcd_write_data(0x47);
    lcd_write_data(0x37);
    lcd_write_data(0x14);
    lcd_write_data(0x14);
    lcd_write_data(0x29);
    lcd_write_data(0x2F);
    
    lcd_write_cmd(0xE1);
    lcd_write_data(0x70);
    lcd_write_data(0x07);
    lcd_write_data(0x0C);
    lcd_write_data(0x08);
    lcd_write_data(0x08);
    lcd_write_data(0x04);
    lcd_write_data(0x2F);
    lcd_write_data(0x33);
    lcd_write_data(0x46);
    lcd_write_data(0x18);
    lcd_write_data(0x15);
    lcd_write_data(0x15);
    lcd_write_data(0x2B);
    lcd_write_data(0x2D);

    lcd_write_cmd(0x21);
    lcd_write_cmd(0x29);
    lcd_write_cmd(0x2C);

    lcd_clear(WHITE);
}

void lcd_set_window(uint16_t xstar,uint16_t ystar,uint16_t xend,uint16_t yend)
{
    lcd_write_cmd(0x2a);
    lcd_write_data16(xstar);
    lcd_write_data16(xend);

    lcd_write_cmd(0x2b);
    lcd_write_data16(ystar);
    lcd_write_data16(yend);

    lcd_write_cmd(0x2c);
}

void lcd_show_dot(uint16_t color)
{
    lcd_set_window(100,100,100,100);
    lcd_write_data16(color);
}

void lcd_show_line(uint16_t color)
{
    uint8_t data[2] = {0,0};
    data[0] = color >> 8;
    data[1] = color & 0xFF; 
    lcd_set_window(0,10,99,10);

    for(uint16_t i = 0; i < 100 ; i ++)
    {
        lcd_buf[2 * i] = data[0];
        lcd_buf[2 * i + 1] = data[1];
    }
    lcd_write_datan(lcd_buf,100);
}

void lcd_clear(uint16_t color)
{
    uint8_t data[2] = {0,0};
    data[0] = color >> 8;
    data[1] = color & 0xFF;
    lcd_set_window(0,0,239,319);

    uint32_t total_pixels = 240 * 320;
    for(uint32_t i = 0; i < total_pixels / 10 ; i ++)
    {
        lcd_buf[2 * i] = data[0];
        lcd_buf[2 * i + 1] = data[1];
    }
    /* 240*320*2 = 153600 bytes → 10 chunks of 15360 bytes each */
    for(uint16_t j = 0 ; j < 10 ; j ++)
    {
        lcd_write_datan(&lcd_buf[j * 15360] , 15360);
    }
}

void lcd_show_picture(uint8_t *img)
{
    unsigned long i = 0;
    unsigned long j = 0;
    lcd_set_window(0, 0, 239, 319);
    for (j = 0; j < 240 * 320; j++)
    {
        lcd_buf[2 * j] = img[2 * i] ;
        lcd_buf[2 * j + 1] =  img[2 * i + 1];
        i ++;
    }

    /* 240*320*2 = 153600 → 10 × 15360 */
    for(j = 0; j < 10; j++)
    {
        lcd_write_datan(&lcd_buf[j * 15360] , 15360);
    }
}

/* ══════════════════════════════════════════════════════════════
 *  文本渲染 (8x16 ASCII font)
 * ══════════════════════════════════════════════════════════════ */

void lcd_draw_char(uint16_t x, uint16_t y, char c, uint16_t fg, uint16_t bg)
{
    if (c < 0x20 || c > 0x7E) c = ' ';
    const uint8_t *glyph = font8x16[c - 0x20];

    lcd_set_window(x, y, x + 7, y + 15);

    uint8_t buf[16 * 8 * 2];  /* 16 rows × 8 pixels × 2 bytes/pixel */
    uint32_t idx = 0;
    for (int row = 0; row < 16; row++) {
        uint8_t bits = glyph[row];
        for (int col = 7; col >= 0; col--) {
            uint16_t color = (bits & (1 << col)) ? fg : bg;
            buf[idx++] = color >> 8;
            buf[idx++] = color & 0xFF;
        }
    }
    lcd_write_datan(buf, sizeof(buf));
}

void lcd_draw_string(uint16_t x, uint16_t y, const char *str, uint16_t fg, uint16_t bg)
{
    while (*str) {
        if (x + 8 > 240 || y + 16 > 320) break;  /* off-screen guard */
        lcd_draw_char(x, y, *str, fg, bg);
        x += 8;
        str++;
    }
}

void lcd_draw_number(uint16_t x, uint16_t y, int num, uint16_t fg, uint16_t bg)
{
    char buf[12];
    snprintf(buf, sizeof(buf), "%d", num);
    lcd_draw_string(x, y, buf, fg, bg);
}

/* ══════════════════════════════════════════════════════════════
 *  辅助绘图
 * ══════════════════════════════════════════════════════════════ */

static void lcd_fill_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                          uint16_t color)
{
    if (x + w > 240 || y + h > 320) return;
    lcd_set_window(x, y, x + w - 1, y + h - 1);
    uint32_t total = (uint32_t)w * h;
    uint8_t c[2] = {color >> 8, color & 0xFF};
    /* fill lcd_buf in 11520-byte chunks */
    for (uint32_t off = 0; off < total; off += 5760) {
        uint32_t chunk = (off + 5760 <= total) ? 5760 : (total - off);
        for (uint32_t i = 0; i < chunk; i++) {
            lcd_buf[2 * i] = c[0];
            lcd_buf[2 * i + 1] = c[1];
        }
        lcd_write_datan(lcd_buf, (uint16_t)(chunk * 2));
    }
}

static void lcd_draw_dot(uint16_t x, uint16_t y, uint16_t color)
{
    lcd_fill_rect(x, y, 6, 6, color);
}

/* ── UTF-8 解码: 返回 Unicode 码点, 指针前进 ── */
static uint16_t utf8_next(const char **s)
{
    uint8_t c = (uint8_t)**s;
    if (c < 0x80) { (*s)++; return c; }       /* ASCII */
    if ((c & 0xE0) == 0xE0) {                  /* 3-byte (CJK) */
        uint16_t u = ((uint16_t)(c & 0x0F)) << 12;
        u |= ((uint16_t)((uint8_t)(*s)[1] & 0x3F)) << 6;
        u |= ((uint16_t)((uint8_t)(*s)[2] & 0x3F));
        *s += 3;
        return u;
    }
    (*s)++; return '?';  /* invalid → '?' */
}

/* ── 二分查找字库索引 ── */
static int16_t font16_find(uint16_t unicode)
{
    int16_t lo = 0, hi = FONT16_COUNT - 1;
    while (lo <= hi) {
        int16_t m = (lo + hi) / 2;
        if (font16_map[m].unicode == unicode) return font16_map[m].data_index;
        if (font16_map[m].unicode < unicode)  lo = m + 1;
        else                                  hi = m - 1;
    }
    return -1;
}

/* ── 绘制 16×16 汉字 ── */
static void lcd_draw_char16(uint16_t x, uint16_t y,
                             uint16_t unicode, uint16_t fg, uint16_t bg)
{
    if (x + 16 > 240 || y + 16 > 320) return;

    int16_t idx = font16_find(unicode);
    if (idx < 0) return;  /* 字库没有此字, 跳过 */

    lcd_set_window(x, y, x + 15, y + 15);
    const uint8_t *bmp = font16_data[idx];
    uint8_t buf[512];  /* 16×16×2 */
    uint32_t bi = 0;
    for (int row = 0; row < 16; row++) {
        uint16_t row_data = ((uint16_t)bmp[row * 2] << 8) | bmp[row * 2 + 1];
        for (int col = 15; col >= 0; col--) {
            uint16_t color = (row_data & (1 << col)) ? fg : bg;
            buf[bi++] = color >> 8;
            buf[bi++] = color & 0xFF;
        }
    }
    lcd_write_datan(buf, sizeof(buf));
}

/* ── 混合字符串: ASCII用8×16, 中文用16×16 ── */
void lcd_puts_cn(uint16_t x, uint16_t y, const char *str,
                  uint16_t fg, uint16_t bg)
{
    while (*str) {
        if (x + 8 > 240 || y + 16 > 320) break;

        uint8_t c = (uint8_t)*str;
        if (c < 0x80) {
            lcd_draw_char(x, y, (char)c, fg, bg);
            x += 8;
            str++;
        } else {
            uint16_t u = utf8_next(&str);
            lcd_draw_char16(x, y, u, fg, bg);
            x += 16;
        }
    }
}

/* ── 水平分隔线 ── */
static void lcd_draw_hline(uint16_t y, uint16_t color)
{
    lcd_fill_rect(4, y, 232, 1, color);
}

/* ── 更新顶栏文字 (清除背景后重绘) ── */
void lcd_set_header(const char *msg, uint16_t color)
{
    lcd_fill_rect(0, 0, 240, 16, DARKBLUE);
    lcd_draw_string(6, 0, msg, color, DARKBLUE);
}

/* ── 区块标题: 左侧 3px 彩色竖条 + 文字 ── */
static void lcd_section_title(uint16_t y, const char *title, uint16_t accent)
{
    lcd_fill_rect(4, y, 3, 14, accent);
    lcd_puts_cn(10, y, title, DARKBLUE, WHITE);
}

/* ── 增强进度条: 10px 高 ── */
static void lcd_progress_bar2(uint16_t x, uint16_t y, uint16_t w,
                               uint8_t percent, uint16_t color)
{
    lcd_fill_rect(x, y, w, 10, LGRAY);
    if (percent > 0) {
        uint16_t fw = (uint16_t)((uint32_t)w * percent / 100);
        if (fw < 3) fw = 3;
        lcd_fill_rect(x, y, fw, 10, color);
    }
}

/* ══════════════════════════════════════════════════════════════
 *  状态页 — 卡片式布局 (240×320)
 * ══════════════════════════════════════════════════════════════ */

void lcd_show_status_page(uint16_t total_ap, uint16_t campus_ap,
                          uint8_t max_ch, uint8_t max_congest,
                          float temp, float hum,
                          uint8_t diag_count, const char *diag0,
                          bool wifi_ok, bool mqtt_ok)
{
    lcd_clear(WHITE);
    char buf[30];

    /* ━━ 顶栏 ━━ */
    lcd_fill_rect(0, 0, 240, 16, DARKBLUE);
    lcd_draw_string(6, 0, "WLAN Monitor v1.0", WHITE, DARKBLUE);
    lcd_draw_hline(16, LGRAY);

    /* ━━ 1. 扫描 ━━ */
    lcd_section_title(19, "WiFi 扫描", BLUE);

    snprintf(buf, sizeof(buf), "AP:%-3u", total_ap);
    lcd_draw_string(10, 37, buf, BLUE, WHITE);
    snprintf(buf, sizeof(buf), "Cam:%-3u", campus_ap);
    lcd_draw_string(68, 37, buf, campus_ap > 0 ? GREEN : BLACK, WHITE);
    snprintf(buf, sizeof(buf), "CH:%-3u", max_ch);
    lcd_draw_string(128, 37, buf, BLUE, WHITE);
    uint16_t bsy_color = (max_congest >= 70) ? RED :
                         (max_congest >= 40) ? YELLOW : GREEN;
    snprintf(buf, sizeof(buf), "Busy:%u%%", max_congest);
    lcd_draw_string(180, 37, buf, bsy_color, WHITE);

    lcd_progress_bar2(10, 55, 180, max_congest, bsy_color);
    snprintf(buf, sizeof(buf), "%u%%", max_congest);
    lcd_draw_string(195, 55, buf, bsy_color, WHITE);

    lcd_draw_hline(73, LGRAY);

    /* ━━ 2. 环境 ━━ */
    lcd_section_title(77, "环境监测", CYAN);

    uint16_t t_color = (temp > 35.0f) ? RED : BLUE;
    snprintf(buf, sizeof(buf), "T: %.1f C", (double)temp);
    lcd_draw_string(10, 95, buf, t_color, WHITE);

    uint16_t h_color = (hum > 80.0f) ? RED : BLUE;
    snprintf(buf, sizeof(buf), "H:  %.1f %%", (double)hum);
    lcd_draw_string(130, 95, buf, h_color, WHITE);

    lcd_draw_hline(113, LGRAY);

    /* ━━ 3. 连接 ━━ */
    lcd_section_title(117, "连接状态", GREEN);

    lcd_draw_dot(12, 138, wifi_ok ? GREEN : RED);
    lcd_draw_string(22, 135, wifi_ok ? "WiFi [OK]" : "WiFi [--]",
                    wifi_ok ? GREEN : RED, WHITE);

    lcd_draw_dot(12, 158, mqtt_ok ? GREEN : RED);
    lcd_draw_string(22, 155, mqtt_ok ? "MQTT [OK]" : "MQTT [--]",
                    mqtt_ok ? GREEN : RED, WHITE);

    lcd_draw_hline(175, LGRAY);

    /* ━━ 4. 诊断 ━━ */
    uint16_t diag_accent = (diag_count > 0) ? YELLOW : GREEN;
    lcd_section_title(179, "智能诊断", diag_accent);

    if (diag_count > 0) {
        snprintf(buf, sizeof(buf), "问题: %u", diag_count);
        lcd_draw_string(10, 197, buf, RED, WHITE);
    } else {
        lcd_draw_string(10, 197, "状态: OK", GREEN, WHITE);
    }

    if (diag0 && diag0[0]) {
        char msg[29];
        strncpy(msg, diag0, 28);
        msg[28] = '\0';
        lcd_draw_string(10, 215, msg, BLACK, WHITE);
    } else {
        lcd_puts_cn(10, 215, "一切正常", GREEN, WHITE);
    }

    lcd_draw_hline(233, LGRAY);

    /* ━━ 5. 系统 ━━ */
    lcd_section_title(237, "系统信息", MAGENTA);

    lcd_puts_cn(10, 255, "传感器: OK", GRAY, WHITE);

    snprintf(buf, sizeof(buf), "AP %u/%u cam", total_ap, campus_ap);
    lcd_draw_string(10, 273, buf, GRAY, WHITE);
    lcd_draw_string(130, 273, "Scan: 3x", GRAY, WHITE);

    /* ━━ 底栏 ━━ */
    lcd_fill_rect(0, 304, 240, 16, DARKBLUE);
    lcd_draw_string(4, 304, "K1:Scan K2:Page K3:Sleep", WHITE, DARKBLUE);
}

/* ══════════════════════════════════════════════════════════════
 *  信道分析页 (K2 切换)
 * ══════════════════════════════════════════════════════════════ */

void lcd_show_channel_page(const wifi_channel_stat_t *ch_stats,
                           uint16_t total_ap, uint16_t campus_ap)
{
    lcd_clear(WHITE);
    char buf[30];

    /* 顶栏 */
    lcd_fill_rect(0, 0, 240, 16, DARKBLUE);
    lcd_draw_string(6, 0, "WLAN Monitor v1.0", WHITE, DARKBLUE);
    lcd_draw_hline(16, LGRAY);

    /* 标题 */
    lcd_section_title(19, "信道分析", CYAN);

    /* 信道列表: 每行 14px, 从 y=37 开始, 覆盖 2.4G+5G */
    int row = 0;
    bool showed_5g_sep = false;
    for (int ch = 1; ch < WIFI_SCANNER_CHANNEL_COUNT; ch++) {
        if (ch_stats[ch].ap_count == 0) continue;

        /* 5GHz band 分隔线 */
        if (ch >= 36 && !showed_5g_sep) {
            showed_5g_sep = true;
            uint16_t sep_y = 37 + row * 14;
            if (sep_y + 14 <= 300) {
                lcd_draw_hline(sep_y - 2, LGRAY);
                lcd_draw_string(6, sep_y, "--- 5GHz ---", GRAY, WHITE);
                row++;
            }
        }

        uint16_t y = 37 + row * 14;
        if (y + 14 > 300) break;  /* 留空间给底栏 */

        /* 信道号 */
        snprintf(buf, sizeof(buf), "CH%-3u", (unsigned)ch);
        lcd_draw_string(4, y, buf, DARKBLUE, WHITE);

        /* 迷你进度条 (宽 90px) */
        uint16_t bar_color = (ch_stats[ch].congestion_score >= 70) ? RED :
                             (ch_stats[ch].congestion_score >= 40) ? YELLOW : GREEN;
        lcd_progress_bar2(48, y + 2, 90, ch_stats[ch].congestion_score, bar_color);

        /* AP 数量 */
        snprintf(buf, sizeof(buf), "%2u", ch_stats[ch].ap_count);
        lcd_draw_string(146, y, buf, BLUE, WHITE);

        /* 拥挤度 */
        snprintf(buf, sizeof(buf), "%3u%%", ch_stats[ch].congestion_score);
        lcd_draw_string(172, y, buf, bar_color, WHITE);

        row++;
    }

    lcd_draw_hline(37 + row * 14 + 2, LGRAY);

    /* 底栏 */
    lcd_fill_rect(0, 304, 240, 16, DARKBLUE);
    lcd_draw_string(4, 304, "K1:Scan K2:Page K3:Sleep", WHITE, DARKBLUE);
}

/* ══════════════════════════════════════════════════════════════
 *  诊断详情页 (K2 第三页)
 * ══════════════════════════════════════════════════════════════ */

void lcd_show_diag_page(const wifi_diagnosis_report_t *diag)
{
    lcd_clear(WHITE);
    char buf[32];

    /* 顶栏 */
    lcd_fill_rect(0, 0, 240, 16, DARKBLUE);
    lcd_draw_string(6, 0, "WLAN Monitor v1.0", WHITE, DARKBLUE);
    lcd_draw_hline(16, LGRAY);

    /* 标题 */
    lcd_section_title(19, "智能诊断", (diag->count > 0) ? YELLOW : GREEN);

    if (diag->count == 0) {
        lcd_puts_cn(30, 130, "一切正常", GREEN, WHITE);
        lcd_puts_cn(10, 160, "未检测到任何网络问题", GRAY, WHITE);
    } else {
        /* 问题总数 */
        snprintf(buf, sizeof(buf), "共 %u 项问题", diag->count);
        lcd_draw_string(10, 37, buf, RED, WHITE);
        lcd_draw_hline(53, LGRAY);

        /* 逐条显示 */
        for (uint8_t i = 0; i < diag->count; i++) {
            uint16_t y = 58 + i * 20;
            if (y + 16 > 300) break;  /* 留空间给底栏 */

            const wifi_diagnosis_t *d = &diag->items[i];

            /* 严重度标记 */
            const char *sev_str;
            uint16_t sev_color;
            switch (d->severity) {
                case 2: sev_str = "[!]"; sev_color = RED;    break;
                case 1: sev_str = "[*]"; sev_color = YELLOW; break;
                default:sev_str = "[-]"; sev_color = GRAY;   break;
            }
            lcd_draw_string(4, y, sev_str, sev_color, WHITE);

            /* 类型标签 */
            const char *type_str = "?";
            uint16_t type_color = BLACK;
            switch (d->type) {
                case DIAG_WEAK_COVERAGE:
                    type_str = "弱覆盖"; type_color = BLUE; break;
                case DIAG_CHANNEL_CONGESTION:
                    type_str = "拥挤"; type_color = RED; break;
                case DIAG_COCHANNEL_INTERFERENCE:
                    type_str = "干扰"; type_color = MAGENTA; break;
                case DIAG_IMBALANCE:
                    type_str = "不均"; type_color = YELLOW; break;
            }
            lcd_puts_cn(30, y, type_str, type_color, WHITE);

            /* 消息（截断到18字符） */
            char short_msg[19];
            strncpy(short_msg, d->message, 18);
            short_msg[18] = '\0';
            lcd_draw_string(68, y, short_msg, BLACK, WHITE);

            /* 间隔线 */
            if (i + 1 < diag->count) {
                lcd_draw_hline(y + 17, LGRAY);
            }
        }
    }

    /* 底栏 */
    lcd_fill_rect(0, 304, 240, 16, DARKBLUE);
    lcd_draw_string(4, 304, "K1:Scan K2:Page K3:Sleep", WHITE, DARKBLUE);
}