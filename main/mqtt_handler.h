#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

/* ─── 配置：优先读取本地 secrets.h（已 gitignore），否则使用占位默认值 ─── */
#if defined(__has_include)
#  if __has_include("secrets.h")
#    include "secrets.h"
#  endif
#endif

#ifndef WIFI_CONNECT_SSID
#define WIFI_CONNECT_SSID     ""
#endif
#ifndef WIFI_CONNECT_PASS
#define WIFI_CONNECT_PASS     ""
#endif

#ifndef MQTT_BROKER_URI
/* 开发测试默认使用 EMQX 公共 Broker；生产环境请替换为私有 Broker + TLS */
#define MQTT_BROKER_URI       "mqtt://broker-cn.emqx.io"
#endif
#ifndef MQTT_USERNAME
#define MQTT_USERNAME         ""
#endif
#ifndef MQTT_PASSWORD
#define MQTT_PASSWORD         ""
#endif

/* 上报主题 */
#define MQTT_TOPIC_REPORT     "wlan-monitor/report"
#define MQTT_TOPIC_STATUS     "wlan-monitor/status"
#define MQTT_TOPIC_CMD        "wlan-monitor/cmd"

/* ─── API ─── */

/**
 * @brief 连接到 WiFi AP 并获取 IP
 * @return ESP_OK 成功
 */
esp_err_t mqtt_wifi_connect(void);

/**
 * @brief 启动 MQTT 客户端并连接 Broker
 * @return ESP_OK 成功
 */
esp_err_t mqtt_client_start(void);

/**
 * @brief 发布 JSON 格式的诊断报告到 MQTT
 * @param json_payload  JSON 字符串
 * @return ESP_OK 成功
 */
esp_err_t mqtt_publish_report(const char *json_payload);

/**
 * @brief 检查 MQTT 是否已连接
 */
bool mqtt_is_connected(void);

/**
 * @brief 检查 WiFi STA 是否已连接
 */
bool wifi_is_connected(void);

/**
 * @brief 获取 MQTT 收到的下一条指令（非阻塞）
 * @return 指令字符串，无指令返回 NULL。调用者不应 free 返回值。
 */
char *mqtt_get_command(void);
