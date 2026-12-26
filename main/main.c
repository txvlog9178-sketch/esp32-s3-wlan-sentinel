#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_system.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "wifi_scanner.h"
#include "mqtt_handler.h"
#include "i2c_init.h"
#include "sht3x.h"
#include "lcd.h"
#include "key.h"

static const char *TAG = "wlan-monitor";

#define SCAN_INTERVAL_MS  30000
#define SCAN_ROUNDS       3
#define ROUND_INTERVAL_MS 3000
#define PING_VERIFY_ROUNDS 3   /* 每 N 轮执行一次 Ping 闭环验证 */

/* ── LCD 页面枚举 ── */
typedef enum {
    LCD_PAGE_STATUS = 0,   /* 状态总览 */
    LCD_PAGE_CHANNEL,      /* 信道分析 */
    LCD_PAGE_DIAG,         /* 诊断详情 */
    LCD_PAGE_MAX
} lcd_page_t;

void app_main(void)
{
    /* ── 1. NVS ── */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "  ESP32-S3智慧校园WLAN智诊系统");
    ESP_LOGI(TAG, "  芯片: ESP32-S3 | ESP-IDF v5.5.4");
    ESP_LOGI(TAG, "  校园网: NCIST | IDP");
    ESP_LOGI(TAG, "  MQTT : " MQTT_BROKER_URI);
    ESP_LOGI(TAG, "========================================");

    /* ── 2. I2C + SHT30 ── */
    ret = i2c_master_init();
    if (ret == ESP_OK) {
        SHT3X_Init(0x44);
    } else {
        ESP_LOGW(TAG, "I2C 初始化失败，跳过传感器");
    }

    /* ── 3. LCD ── */
    lcd_init();
    lcd_clear(WHITE);
    lcd_draw_string(30, 100, "WLAN Monitor", DARKBLUE, WHITE);
    lcd_puts_cn(50, 125, "启动中...", GRAY, WHITE);

    /* ── 4. 按键 ── */
    Key_Init();
    Key_Timer_Start();

    /* ── 5. 校园网过滤器 ── */
    const char *campus_prefixes[] = {"NCIST", "IDP"};
    wifi_scanner_set_campus_filter(campus_prefixes, 2);

    /* ── 6. WiFi 扫描模块 ── */
    ret = wifi_scanner_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "WiFi扫描初始化失败: %s", esp_err_to_name(ret));
        lcd_puts_cn(30, 150, "WiFi 失败", RED, WHITE);
        return;
    }

    /* ── 7. 连接 WiFi ── */
    bool wifi_ok = false;
    ret = mqtt_wifi_connect();
    if (ret == ESP_OK) {
        wifi_ok = true;
    } else {
        ESP_LOGW(TAG, "WiFi 连接失败，离线模式运行");
    }

    /* ── 8. MQTT ── */
    bool mqtt_ok = false;
    ret = mqtt_client_start();
    if (ret == ESP_OK) {
        mqtt_ok = true;
    } else {
        ESP_LOGW(TAG, "MQTT 启动失败，仅本地诊断");
    }

    lcd_puts_cn(30, 150, wifi_ok ? "WiFi [OK]" : "WiFi [--]", wifi_ok ? GREEN : RED, WHITE);
    lcd_puts_cn(30, 170, mqtt_ok ? "MQTT [OK]" : "MQTT [--]", mqtt_ok ? GREEN : RED, WHITE);

    /* ── 9. 诊断循环 ── */
    uint32_t round = 0;
    lcd_page_t lcd_page = LCD_PAGE_STATUS;

    while (1) {
        round++;
        ESP_LOGI(TAG, "");
        ESP_LOGI(TAG, ">>> 第 %lu 轮诊断开始 <<<", round);

        /* ── 扫描前处理积压的 MQTT 指令 ── */
        char *pre_cmd_raw;
        while ((pre_cmd_raw = mqtt_get_command()) != NULL) {
            ESP_LOGI(TAG, "MQTT pre-scan cmd raw: %s", pre_cmd_raw);
            char pre_cmd[32];
            const char *p = strstr(pre_cmd_raw, "\"msg\":\"");
            if (p) {
                p += 7;
                size_t i = 0;
                while (*p && *p != '\"' && i < sizeof(pre_cmd) - 1)
                    pre_cmd[i++] = *p++;
                pre_cmd[i] = '\0';
            } else {
                strncpy(pre_cmd, pre_cmd_raw, sizeof(pre_cmd) - 1);
                pre_cmd[sizeof(pre_cmd) - 1] = '\0';
            }
            ESP_LOGI(TAG, "MQTT pre-scan cmd: %s", pre_cmd);
            if (strcmp(pre_cmd, "sleep") == 0) {
                ESP_LOGI(TAG, "MQTT -> SLEEP (pre-scan)");
                lcd_clear(WHITE);
                lcd_puts_cn(30, 130, "进入休眠...", GRAY, WHITE);
                lcd_puts_cn(40, 155, "按任意键唤醒", GRAY, WHITE);
                vTaskDelay(pdMS_TO_TICKS(500));
                lcd_off();
                while (1) {
                    vTaskDelay(pdMS_TO_TICKS(200));
                    if (Key_GetNum() != 0) break;
                }
                ESP_LOGI(TAG, "Key wakeup!");
                lcd_on();
                lcd_clear(WHITE);
                lcd_puts_cn(40, 140, "唤醒中...", GRAY, WHITE);
            }
            /* scan/page 在扫描前无意义，跳过；page 等扫描后在 wait loop 处理 */
        }

        /* ── 扫描中提示 ── */
        lcd_set_header("Scanning...", YELLOW);

        /* ── 扫描 ── */
        wifi_scan_result_t result;
        ret = wifi_scanner_scan_multi(&result, SCAN_ROUNDS, ROUND_INTERVAL_MS);
        if (ret != ESP_OK || result.count == 0) {
            ESP_LOGW(TAG, "扫描失败或无 AP");
            wifi_scanner_free_result(&result);
            lcd_puts_cn(30, 190, "扫描失败", RED, WHITE);
            vTaskDelay(pdMS_TO_TICKS(SCAN_INTERVAL_MS));
            continue;
        }

        /* ── 诊断 ── */
        wifi_diagnosis_report_t diag;
        wifi_scanner_diagnose(&result, &diag);

        /* ── 本地日志 ── */
        wifi_scanner_log_report(&result, &diag);

        /* ── Ping 闭环验证（离线模式） ── */
        if (!mqtt_is_connected() && (round % PING_VERIFY_ROUNDS == 0)) {
            wifi_scan_record_t *best = NULL;
            for (uint16_t i = 0; i < result.count; i++) {
                if (result.records[i].is_campus) {
                    best = &result.records[i];
                    break;
                }
            }
            if (best && best->ssid[0] != '\0') {
                wifi_ping_result_t ping_res;
                esp_err_t ping_ret = wifi_scanner_ping_verify(
                    (const char *)best->ssid, best->bssid,
                    best->channel, 4, &ping_res);
                if (ping_ret == ESP_OK && ping_res.success) {
                    ESP_LOGI(TAG, "Ping 闭环: %s 可达, 丢包=%u%% RTT=%u ms",
                             best->ssid, ping_res.loss_percent, ping_res.rtt_avg_ms);
                } else {
                    ESP_LOGW(TAG, "Ping 闭环: %s 不可达 (%s)",
                             best->ssid,
                             ping_ret == ESP_OK ? "100%丢包" : esp_err_to_name(ping_ret));
                }
            }
        }

        /* ── SHT30 温湿度 ── */
        float sht_temp = 0, sht_hum = 0;
        bool sht_ok = false;
        etError sht_err = SHT3X_GetTempAndHumi(&sht_temp, &sht_hum,
                                                REPEATAB_MEDIUM, MODE_POLLING, 200);
        if (sht_err == NO_ERROR) {
            sht_ok = true;
            ESP_LOGI(TAG, "SHT30: %.1f°C / %.1f%%", (double)sht_temp, (double)sht_hum);
        }

        /* ── 找到最拥挤信道和诊断摘要 ── */
        uint8_t max_ch = 0, max_congest = 0;
        for (uint16_t i = 1; i < WIFI_SCANNER_CHANNEL_COUNT; i++) {
            if (result.channel_stats[i].ap_count > 0 &&
                result.channel_stats[i].congestion_score > max_congest) {
                max_congest = result.channel_stats[i].congestion_score;
                max_ch = i;
            }
        }

        /* ── 更新连接状态 ── */
        wifi_ok = wifi_is_connected();
        mqtt_ok = mqtt_is_connected();

        /* ── LCD 显示 ── */
        switch (lcd_page) {
        case LCD_PAGE_CHANNEL: {
            lcd_show_channel_page(result.channel_stats,
                                  result.count, result.campus_count);
            break;
        }
        case LCD_PAGE_DIAG: {
            lcd_show_diag_page(&diag);
            break;
        }
        case LCD_PAGE_STATUS:
        default: {
            const char *diag_msg = (diag.count > 0) ? diag.items[0].message : "";
            lcd_show_status_page(result.count, result.campus_count,
                                 max_ch, max_congest,
                                 (double)sht_temp, (double)sht_hum,
                                 diag.count, diag_msg,
                                 wifi_ok, mqtt_ok);
            break;
        }
        }

        /* ── MQTT 上报 ── */
        char *json = wifi_scanner_to_json(&result, &diag,
                                          sht_ok ? &sht_temp : NULL,
                                          sht_ok ? &sht_hum : NULL);
        if (json) {
            ESP_LOGI(TAG, "MQTT 上报: %s", json);
            esp_err_t pub_ret = mqtt_publish_report(json);
            if (pub_ret != ESP_OK) {
                ESP_LOGW(TAG, "MQTT 上报失败: %s", esp_err_to_name(pub_ret));
            }
            free(json);
        }

        /* ── 保存显示所需数据（free 之前） ── */
        uint16_t saved_count = result.count;
        uint16_t saved_campus = result.campus_count;

        wifi_scanner_free_result(&result);

        /* ── 按键轮询等待（每 100ms 检查一次按键） ── */
        ESP_LOGI(TAG, ">>> 等待 %lus (按键监听中...) >>>", SCAN_INTERVAL_MS / 1000);
        for (int tick = 0; tick < (SCAN_INTERVAL_MS / 100); tick++) {
            vTaskDelay(pdMS_TO_TICKS(100));
            uint8_t key = Key_GetNum();
            if (key == 1) {
                ESP_LOGI(TAG, "KEY1: 手动触发扫描");
                lcd_set_header("Scanning...", YELLOW);
                break;  /* 立即退出等待，触发扫描 */
            } else if (key == 2) {
                lcd_page = (lcd_page + 1) % LCD_PAGE_MAX;
                ESP_LOGI(TAG, "KEY2: 切换页面 -> %d", lcd_page);
                switch (lcd_page) {
                case LCD_PAGE_CHANNEL:
                    lcd_show_channel_page(result.channel_stats,
                                          saved_count, saved_campus);
                    break;
                case LCD_PAGE_DIAG:
                    lcd_show_diag_page(&diag);
                    break;
                default:
                    lcd_show_status_page(saved_count, saved_campus,
                                         max_ch, max_congest,
                                         (double)sht_temp, (double)sht_hum,
                                         diag.count,
                                         (diag.count > 0) ? diag.items[0].message : "",
                                         wifi_ok, mqtt_ok);
                    break;
                }
            }

            /* ── KEY3 长按 2s → 休眠 ── */
            if (Key_GetHoldMs(3) >= 2000) {
                ESP_LOGI(TAG, "KEY3 long-press -> SLEEP");
                lcd_clear(WHITE);
                lcd_puts_cn(30, 130, "进入休眠...", GRAY, WHITE);
                lcd_puts_cn(40, 155, "按任意键唤醒", GRAY, WHITE);
                vTaskDelay(pdMS_TO_TICKS(500));
                lcd_off();

                /* 等待唤醒 */
                while (1) {
                    vTaskDelay(pdMS_TO_TICKS(200));
                    if (Key_GetNum() != 0) break;
                }

                /* 唤醒 → 直接触发新扫描 */
                ESP_LOGI(TAG, "Key wakeup!");
                lcd_on();
                lcd_clear(WHITE);
                lcd_puts_cn(40, 140, "唤醒中...", GRAY, WHITE);
                break;  /* 退出等待，进入下一轮扫描 */
            }

            /* ── MQTT 远程指令 ── */
            char *cmd_raw = mqtt_get_command();
            if (cmd_raw) {
                ESP_LOGI(TAG, "MQTT cmd raw: %s", cmd_raw);

                /* 支持纯文本 "scan" 和 JSON {"msg":"scan"} 两种格式 */
                char cmd[32];
                const char *p = strstr(cmd_raw, "\"msg\":\"");
                if (p) {
                    /* JSON 格式: 提取 "msg":"..." 的值 */
                    p += 7;  /* 跳过 "msg":" */
                    size_t i = 0;
                    while (*p && *p != '\"' && i < sizeof(cmd) - 1)
                        cmd[i++] = *p++;
                    cmd[i] = '\0';
                } else {
                    /* 纯文本格式: 原样使用（跳过首尾空白） */
                    strncpy(cmd, cmd_raw, sizeof(cmd) - 1);
                    cmd[sizeof(cmd) - 1] = '\0';
                }
                ESP_LOGI(TAG, "MQTT cmd: %s", cmd);

                if (strcmp(cmd, "scan") == 0) {
                    lcd_set_header("Scanning...", YELLOW);
                    break;  /* 立即触发扫描 */
                } else if (strcmp(cmd, "sleep") == 0) {
                    ESP_LOGI(TAG, "MQTT -> SLEEP");
                    lcd_clear(WHITE);
                    lcd_puts_cn(30, 130, "进入休眠...", GRAY, WHITE);
                    lcd_puts_cn(40, 155, "按任意键唤醒", GRAY, WHITE);
                    vTaskDelay(pdMS_TO_TICKS(500));
                    lcd_off();
                    while (1) {
                        vTaskDelay(pdMS_TO_TICKS(200));
                        if (Key_GetNum() != 0) break;
                    }
                    lcd_on();
                    lcd_clear(WHITE);
                    lcd_puts_cn(40, 140, "唤醒中...", GRAY, WHITE);
                    break;
                } else if (strncmp(cmd, "page:", 5) == 0) {
                    int pg = cmd[5] - '0';
                    if (pg >= 0 && pg < LCD_PAGE_MAX) {
                        lcd_page = (lcd_page_t)pg;
                        ESP_LOGI(TAG, "MQTT -> page:%d", pg);
                        /* 立即刷新 LCD，与 KEY2 行为一致 */
                        switch (lcd_page) {
                        case LCD_PAGE_CHANNEL:
                            lcd_show_channel_page(result.channel_stats,
                                                  saved_count, saved_campus);
                            break;
                        case LCD_PAGE_DIAG:
                            lcd_show_diag_page(&diag);
                            break;
                        default:
                            lcd_show_status_page(saved_count, saved_campus,
                                                 max_ch, max_congest,
                                                 (double)sht_temp, (double)sht_hum,
                                                 diag.count,
                                                 (diag.count > 0) ? diag.items[0].message : "",
                                                 wifi_ok, mqtt_ok);
                            break;
                        }
                    }
                }
            }
        }
    }
}
