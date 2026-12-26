#ifndef __MYLCD_H_
#define __MYLCD_H_

#include <stdint.h>
#include <stdbool.h>
#include "wifi_scanner.h"

#define LCD_RST(x) x ? gpio_set_level(GPIO_NUM_21,1) : gpio_set_level(GPIO_NUM_21,0)
#define LCD_DC(x)  x ? gpio_set_level(GPIO_NUM_47,1) : gpio_set_level(GPIO_NUM_47,0)
#define LCD_CS(x)  x ? gpio_set_level(GPIO_NUM_48,1) : gpio_set_level(GPIO_NUM_48,0)
#define LCD_BLK(x) x ? gpio_set_level(GPIO_NUM_40,1) : gpio_set_level(GPIO_NUM_40,0)

#define WHITE           0xFFFF      /* 白色 */
#define BLACK           0x0000      /* 黑色 */
#define RED             0xF800      /* 红色 */
#define GREEN           0x07E0      /* 绿色 */
#define BLUE            0x001F      /* 蓝色 */ 
#define MAGENTA         0XF81F      /* 品红色/紫红色 = BLUE + RED */
#define YELLOW          0XFFE0      /* 黄色 = GREEN + RED */
#define CYAN            0X07FF      /* 青色 = GREEN + BLUE */  
#define BROWN           0XBC40      /* 棕色 */
#define BRRED           0XFC07      /* 棕红色 */
#define GRAY            0X8430      /* 灰色 */ 
#define DARKBLUE        0X01CF      /* 深蓝色 */
#define LIGHTBLUE       0X7D7C      /* 浅蓝色 */ 
#define GRAYBLUE        0X5458      /* 灰蓝色 */ 
#define LIGHTGREEN      0X841F      /* 浅绿色 */  
#define LGRAY           0XC618      /* 浅灰色(PANNEL),窗体背景色 */ 
#define LGRAYBLUE       0XA651      /* 浅灰蓝色(中间层颜色) */ 
#define LBBLUE          0X2B12      /* 浅棕蓝色(选择条目的反色) */ 

void lcd_init(void);
void lcd_on(void);
void lcd_off(void);
void lcd_set_header(const char *msg, uint16_t color);
void lcd_show_dot(uint16_t color);
void lcd_show_line(uint16_t color);
void lcd_clear(uint16_t color);
void lcd_show_picture(uint8_t *img);

/* ── 文本渲染 (8x16 ASCII) ── */
void lcd_draw_char(uint16_t x, uint16_t y, char c, uint16_t fg, uint16_t bg);
void lcd_draw_string(uint16_t x, uint16_t y, const char *str, uint16_t fg, uint16_t bg);
void lcd_draw_number(uint16_t x, uint16_t y, int num, uint16_t fg, uint16_t bg);
/* 混合字符串: ASCII 8x16 + 中文 16x16 */
void lcd_puts_cn(uint16_t x, uint16_t y, const char *str, uint16_t fg, uint16_t bg);

void lcd_show_channel_page(const wifi_channel_stat_t *ch_stats,
                           uint16_t total_ap, uint16_t campus_ap);
void lcd_show_diag_page(const wifi_diagnosis_report_t *diag);

void lcd_show_status_page(uint16_t total_ap, uint16_t campus_ap,
                          uint8_t max_ch, uint8_t max_congest,
                          float temp, float hum,
                          uint8_t diag_count, const char *diag0,
                          bool wifi_ok, bool mqtt_ok);
#endif