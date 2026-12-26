#pragma once

/*
 * 复制本文件为 secrets.h 并填入本地配置（main/secrets.h 已加入 .gitignore，切勿提交到仓库）。
 */

#define WIFI_CONNECT_SSID     "YOUR_WIFI_SSID"
#define WIFI_CONNECT_PASS     "YOUR_WIFI_PASSWORD"

/* 开发测试可使用 EMQX 公共 Broker；生产部署请替换为私有 Broker + TLS */
#define MQTT_BROKER_URI       "mqtt://broker-cn.emqx.io"
#define MQTT_USERNAME         ""
#define MQTT_PASSWORD         ""
