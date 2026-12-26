#ifndef __LED_H_
#define __LED_H_

#include "driver/gpio.h"

/* ── LED GPIO 配置 ───────────────────────────────────────
 * 默认 GPIO_NUM_NC 表示禁用（因 GPIO38 与 KEY1 冲突）。
 * 如果 PCB 上 LED 连到了其他空闲引脚，改为对应 GPIO，
 * 例如 GPIO_NUM_6，然后在 app_main 调用 led_init()。
 * ESP32-S3 空闲候选: GPIO1,2,3,6,7,8,9,10,14,15,16,17,18,19,20,39,41-46
 * ─────────────────────────────────────────────────────── */
#define LED_GPIO  GPIO_NUM_NC   /* GPIO_NUM_NC = -1 = 禁用 */

void led_init(void);
void led_toggle(void);
void led_on(void);
void led_off(void);
#endif
