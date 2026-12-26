#include "led.h"
#include "driver/gpio.h"
#include <stdio.h>

void led_init(void)
{
    if (LED_GPIO < 0) {
        printf("LED: GPIO 未配置 (与 KEY1/GPIO38 冲突)，已禁用\r\n");
        return;
    }

    gpio_config_t gpio_cfg = {
        .intr_type = GPIO_INTR_DISABLE,
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = (LED_GPIO >= 0) ? (1ULL << LED_GPIO) : 0,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .pull_up_en = GPIO_PULLUP_DISABLE,
    };
    esp_err_t err = gpio_config(&gpio_cfg);
    if (err != ESP_OK) {
        printf("LED: gpio_config 失败!\r\n");
        return;
    }
    gpio_set_level(LED_GPIO, 0);  /* 默认熄灭 */
    printf("LED: GPIO%d 初始化成功\r\n", LED_GPIO);
}

void led_toggle(void)
{
    if (LED_GPIO < 0) return;
    gpio_set_level(LED_GPIO, gpio_get_level(LED_GPIO) ? 0 : 1);
}

void led_on(void)
{
    if (LED_GPIO < 0) return;
    gpio_set_level(LED_GPIO, 1);
}

void led_off(void)
{
    if (LED_GPIO < 0) return;
    gpio_set_level(LED_GPIO, 0);
}

/* ── 保留旧接口兼容，直接操作任意引脚 ── */
void gpio_toggle(gpio_num_t gpio_num)
{
    if (gpio_num < 0) return;
    gpio_set_level(gpio_num, gpio_get_level(gpio_num) ? 0 : 1);
}
