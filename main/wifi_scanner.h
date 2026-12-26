#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

/* ─── 常量 ─── */

#define WIFI_SCANNER_MAX_AP         64      /* 单次扫描最大 AP 数 */
/* 索引 0 不用；ESP32-S3 射频硬件仅支持 2.4GHz（CH1-13），数组长度预留 5GHz 扩展以便平滑迁移至 ESP32-C5 */
#define WIFI_SCANNER_CHANNEL_COUNT  166

/* ─── 信道统计 ─── */

typedef struct {
    uint8_t  channel;           /* 信道号 */
    uint16_t ap_count;          /* 该信道 AP 数量 */
    int8_t   rssi_min;          /* 最弱信号（数值最小，如 -85） */
    int8_t   rssi_max;          /* 最强信号（数值最大，如 -40） */
    int8_t   rssi_avg;          /* 平均信号强度 */
    uint16_t same_ch_overlap;   /* 同信道重叠 AP 数量（RSSI 差 < 15dB 的组合） */
    uint8_t  congestion_score;  /* 拥挤度评分 0-100，越高越拥挤 */
} wifi_channel_stat_t;

/* ─── 同频干扰告警 ─── */

typedef struct {
    char    ap1_ssid[33];
    uint8_t ap1_bssid[6];
    int8_t  ap1_rssi;
    char    ap2_ssid[33];
    uint8_t ap2_bssid[6];
    int8_t  ap2_rssi;
    uint8_t channel;
    uint8_t severity;           /* 0=轻微 1=中等 2=严重 */
} wifi_interference_alert_t;

/* ─── 单条 AP 记录 ─── */

typedef struct {
    char     ssid[33];
    uint8_t  bssid[6];
    int8_t   rssi;
    int8_t   rssi_avg;          /* 多轮平均（单次扫描 = rssi） */
    uint8_t  channel;
    uint16_t authmode;
    uint8_t  phy_11b:1;
    uint8_t  phy_11g:1;
    uint8_t  phy_11n:1;
    uint8_t  wps:1;
    uint8_t  round_count;       /* 该 AP 出现的轮次 */
    bool     is_campus;         /* 是否匹配校园网前缀 */
} wifi_scan_record_t;

/* ─── 扫描结果汇总 ─── */

typedef struct {
    wifi_scan_record_t    *records;
    uint16_t               count;
    uint16_t               capacity;
    int64_t                timestamp_ms;
    wifi_channel_stat_t    channel_stats[WIFI_SCANNER_CHANNEL_COUNT];
    uint16_t               campus_count; /* 校园网 AP 数量 */
} wifi_scan_result_t;

/* ─── 诊断报告 ─── */

typedef enum {
    DIAG_WEAK_COVERAGE,          /* 弱覆盖 */
    DIAG_CHANNEL_CONGESTION,     /* 信道拥挤 */
    DIAG_COCHANNEL_INTERFERENCE, /* 同频干扰 */
    DIAG_IMBALANCE,              /* 信道负载不均 */
} wifi_diag_type_t;

typedef struct {
    wifi_diag_type_t type;
    uint8_t          severity;   /* 0=提示 1=关注 2=警告 */
    char             message[256];
    uint8_t          channel;    /* 相关信道，0 表示不适用 */
} wifi_diagnosis_t;

#define WIFI_DIAG_MAX 16

typedef struct {
    wifi_diagnosis_t items[WIFI_DIAG_MAX];
    uint8_t          count;
} wifi_diagnosis_report_t;

/* ─── API ─── */

/**
 * @brief 设置校园网 SSID 前缀过滤器
 * @param prefixes  前缀字符串数组，例如 {"NCIST", "IDP"}
 * @param count     数组元素数量
 */
void wifi_scanner_set_campus_filter(const char *prefixes[], uint8_t count);

/**
 * @brief 判断一个 SSID 是否匹配校园网前缀
 */
bool wifi_scanner_is_campus_ap(const char *ssid);

/**
 * @brief 初始化 WiFi 扫描模块（含 TCP/IP、WiFi STA、事件循环）
 */
esp_err_t wifi_scanner_init(void);

/**
 * @brief 执行一次全信道扫描
 */
esp_err_t wifi_scanner_scan(wifi_scan_result_t *result, uint32_t timeout_ms);

/**
 * @brief 执行多轮扫描并计算 RSSI 均值
 * @param rounds  扫描轮数（建议 3-5）
 * @param interval_ms 轮间间隔
 */
esp_err_t wifi_scanner_scan_multi(wifi_scan_result_t *result,
                                  uint8_t rounds, uint32_t interval_ms);

/**
 * @brief 释放扫描结果
 */
void wifi_scanner_free_result(wifi_scan_result_t *result);

/**
 * @brief 分析信道拥挤度（填充 result->channel_stats）
 */
void wifi_scanner_analyze_channels(wifi_scan_result_t *result);

/**
 * @brief 生成智能诊断报告
 */
void wifi_scanner_diagnose(const wifi_scan_result_t *result,
                           wifi_diagnosis_report_t *report);

/**
 * @brief RSSI → 信号等级
 */
const char *wifi_scanner_rssi_to_level(int8_t rssi);

/**
 * @brief 打印完整诊断报告（扫描结果 + 信道分析 + 诊断建议）
 */
void wifi_scanner_log_report(const wifi_scan_result_t *result,
                             const wifi_diagnosis_report_t *report);

/**
 * @brief 将扫描结果和传感器数据序列化为 JSON 字符串（调用者负责 free）
 * @param temp_c  温度(°C)，可为 NULL
 * @param hum_pct 湿度(%RH)，可为 NULL
 * @return JSON 字符串（需 free），失败返回 NULL
 */
char *wifi_scanner_to_json(const wifi_scan_result_t *result,
                           const wifi_diagnosis_report_t *report,
                           const float *temp_c,
                           const float *hum_pct);

/* ─── 闭环验证 ─── */

typedef struct {
    uint8_t  sent;           /* 发送的 Ping 数量 */
    uint8_t  received;       /* 收到的回复数量 */
    uint8_t  loss_percent;   /* 丢包率 % */
    uint16_t rtt_min_ms;     /* 最小时延 ms */
    uint16_t rtt_max_ms;     /* 最大时延 ms */
    uint16_t rtt_avg_ms;     /* 平均时延 ms */
    bool     success;        /* 是否至少收到 1 个回复 */
} wifi_ping_result_t;

/**
 * @brief 连接指定 AP 并执行 Ping 验证
 * @param ssid   目标 AP 的 SSID
 * @param bssid  目标 AP 的 BSSID（可为 NULL）
 * @param channel 目标 AP 的信道
 * @param count  Ping 次数
 * @param[out] result  Ping 结果
 * @return ESP_OK 成功，其他值失败
 */
esp_err_t wifi_scanner_ping_verify(const char *ssid, const uint8_t *bssid,
                                   uint8_t channel, uint8_t count,
                                   wifi_ping_result_t *result);
