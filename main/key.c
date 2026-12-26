#include "key.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"
#include "esp_log.h"
#include <stdint.h>

static const char *TAG = "KEY";

/* ── 引脚映射 ── */
#define KEY1_PIN GPIO_NUM_38
#define KEY2_PIN GPIO_NUM_36
#define KEY3_PIN GPIO_NUM_35

volatile uint8_t Key_Num = 0;       /* 按键事件: 1=KEY1 2=KEY2 3=KEY3, 0=无 */
static volatile uint32_t key_hold[4] = {0};  /* 各键持续按下时间 (ms) */

static TimerHandle_t key_timer = NULL;

/* ── 读取原始按键状态 (0=无按键, 1/2/3=对应按键) ── */
static uint8_t Key_GetState(void)
{
    /* 低电平有效 (按下 = GND, 上拉至高电平) */
    if (gpio_get_level(KEY1_PIN) == 0) return 1;
    if (gpio_get_level(KEY2_PIN) == 0) return 2;
    if (gpio_get_level(KEY3_PIN) == 0) return 3;
    return 0;
}

/* ── 定时器回调: 每 1ms 调用, 状态机去抖 ── */
static void key_timer_cb(TimerHandle_t xTimer)
{
    static uint16_t stable_cnt[4] = {0}; /* 每种状态的稳定计数 (ms) */
    static uint8_t  confirmed = 0;       /* 上次确认的稳定状态 */
    uint8_t st = Key_GetState();         /* 当前原始状态 0~3 */

    /* 递增当前状态计数，清零其他状态 */
    for (int i = 0; i < 4; i++) {
        if (i == st) {
            if (stable_cnt[i] < 65535) stable_cnt[i]++;
        } else {
            stable_cnt[i] = 0;
        }
        /* 同步对外可见的 hold 时间 */
        key_hold[i] = stable_cnt[i];
    }

    /* 稳定 30ms 后确认按下 */
    if (stable_cnt[st] == 30 && st != confirmed) {
        confirmed = st;
        if (st != 0) {
            Key_Num = st;
            ESP_LOGD(TAG, "Key %u pressed", st);
        }
    }

    /* 无按键稳定 → 复位 */
    if (stable_cnt[0] == 30) {
        confirmed = 0;
    }
}

uint32_t Key_GetHoldMs(uint8_t key)
{
    if (key >= 1 && key <= 3) return key_hold[key];
    return 0;
}

bool Key_IsPressed(uint8_t key)
{
    if (key >= 1 && key <= 3) return key_hold[key] > 30;
    return false;
}

void Key_Init(void)
{
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << KEY1_PIN) | (1ULL << KEY2_PIN) | (1ULL << KEY3_PIN),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    esp_err_t err = gpio_config(&io_conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "GPIO config failed: %s", esp_err_to_name(err));
    } else {
        ESP_LOGI(TAG, "GPIO init OK (K1:38 K2:36 K3:35)");
    }
}

void Key_Timer_Start(void)
{
    key_timer = xTimerCreate("key_timer",
                              pdMS_TO_TICKS(1),   /* 1ms 周期 */
                              pdTRUE,              /* 自动重载 */
                              NULL,
                              key_timer_cb);
    if (key_timer == NULL) {
        ESP_LOGE(TAG, "Timer create FAILED! Keys will not work!");
        return;
    }

    if (xTimerStart(key_timer, 0) != pdPASS) {
        ESP_LOGE(TAG, "Timer start FAILED!");
    } else {
        ESP_LOGI(TAG, "Timer started (1ms, 30ms debounce)");
    }
}

uint8_t Key_GetNum(void)
{
    uint8_t tmp;
    if (Key_Num) {
        tmp = Key_Num;
        Key_Num = 0;
        return tmp;
    }
    return 0;
}
