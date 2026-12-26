#include "wifi_scanner.h"

#include <string.h>
#include <stdlib.h>

#include "cJSON.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "ping/ping_sock.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

static const char *TAG = "wifi-scanner";

/* 事件位 */
#define SCAN_DONE_BIT   BIT0
#define CONNECTED_BIT   BIT1
#define PING_DONE_BIT   BIT2

static EventGroupHandle_t s_scan_event_group;

/* ─── 校园网过滤器 ─── */
#define CAMPUS_FILTER_MAX 8
static const char *s_campus_prefixes[CAMPUS_FILTER_MAX];
static uint8_t     s_campus_prefix_count;

void wifi_scanner_set_campus_filter(const char *prefixes[], uint8_t count)
{
    if (count > CAMPUS_FILTER_MAX) count = CAMPUS_FILTER_MAX;
    s_campus_prefix_count = count;
    for (uint8_t i = 0; i < count; i++) {
        s_campus_prefixes[i] = prefixes[i];
    }
}

bool wifi_scanner_is_campus_ap(const char *ssid)
{
    if (!ssid || ssid[0] == '\0') return false;
    if (s_campus_prefix_count == 0) return true;
    for (uint8_t i = 0; i < s_campus_prefix_count; i++) {
        if (strncmp(ssid, s_campus_prefixes[i], strlen(s_campus_prefixes[i])) == 0) {
            return true;
        }
    }
    return false;
}

/* Ping 上下文 */
typedef struct {
    wifi_ping_result_t *result;
    uint16_t            rtt_sum;
    uint8_t             count;
    EventGroupHandle_t  eg;
} ping_ctx_t;

/* ═══════════════════════════════════════════════════════
 *  内部辅助
 * ═══════════════════════════════════════════════════════ */

static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    if (event_id == WIFI_EVENT_SCAN_DONE) {
        xEventGroupSetBits(s_scan_event_group, SCAN_DONE_BIT);
    } else if (event_id == WIFI_EVENT_STA_CONNECTED) {
        xEventGroupSetBits(s_scan_event_group, CONNECTED_BIT);
    }
}


static int rssi_cmp_desc(const void *a, const void *b)
{
    const wifi_scan_record_t *ra = a, *rb = b;
    return (int)rb->rssi - (int)ra->rssi; /* 强 → 弱 */
}

static bool bssid_eq(const uint8_t *a, const uint8_t *b)
{
    return memcmp(a, b, 6) == 0;
}

const char *wifi_scanner_rssi_to_level(int8_t rssi)
{
    if (rssi >= -50) return "优秀";
    if (rssi >= -60) return "良好";
    if (rssi >= -70) return "一般";
    if (rssi >= -80) return "较弱";
    return "极弱";
}

static const char *diag_type_str(wifi_diag_type_t t)
{
    switch (t) {
    case DIAG_WEAK_COVERAGE:        return "弱覆盖";
    case DIAG_CHANNEL_CONGESTION:   return "信道拥挤";
    case DIAG_COCHANNEL_INTERFERENCE:return "同频干扰";
    case DIAG_IMBALANCE:            return "信道负载不均";
    default: return "未知";
    }
}

static const char *severity_icon(uint8_t s)
{
    switch (s) {
    case 0: return "[提示]";
    case 1: return "[关注]";
    case 2: return "[警告]";
    default: return "[--]";
    }
}

/* ═══════════════════════════════════════════════════════
 *  初始化
 * ═══════════════════════════════════════════════════════ */

esp_err_t wifi_scanner_init(void)
{
    s_scan_event_group = xEventGroupCreate();
    if (!s_scan_event_group) {
        ESP_LOGE(TAG, "创建事件组失败");
        return ESP_ERR_NO_MEM;
    }

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_err_t ret = esp_wifi_init(&cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "WiFi 初始化失败: %s", esp_err_to_name(ret));
        return ret;
    }

    /* 注册 WiFi 事件处理器 */
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL, NULL));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ret = esp_wifi_start();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "WiFi 启动失败: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG, "WiFi 扫描模块初始化完成");
    return ESP_OK;
}

/* ═══════════════════════════════════════════════════════
 *  单次扫描
 * ═══════════════════════════════════════════════════════ */

esp_err_t wifi_scanner_scan(wifi_scan_result_t *result, uint32_t timeout_ms)
{
    if (!result) return ESP_ERR_INVALID_ARG;

    memset(result, 0, sizeof(*result));
    result->timestamp_ms = esp_log_timestamp();

    if (!timeout_ms) timeout_ms = 15000;

    xEventGroupClearBits(s_scan_event_group, SCAN_DONE_BIT);

    wifi_scan_config_t scan_cfg = {
        .ssid        = NULL,
        .bssid       = NULL,
        .channel     = 0,
        .show_hidden = false,
        .scan_type   = WIFI_SCAN_TYPE_ACTIVE,
        .scan_time   = { .active = { .min = 40, .max = 120 } },
    };

    esp_err_t ret = esp_wifi_scan_start(&scan_cfg, true);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "启动扫描失败: %s", esp_err_to_name(ret));
        return ret;
    }

    EventBits_t bits = xEventGroupWaitBits(
        s_scan_event_group, SCAN_DONE_BIT,
        pdTRUE, pdFALSE, pdMS_TO_TICKS(timeout_ms));

    if (!(bits & SCAN_DONE_BIT)) {
        ESP_LOGE(TAG, "扫描超时 (%lu ms)", timeout_ms);
        return ESP_ERR_TIMEOUT;
    }

    uint16_t ap_count = 0;
    ESP_ERROR_CHECK(esp_wifi_scan_get_ap_num(&ap_count));
    if (ap_count == 0) {
        result->count = 0;
        return ESP_OK;
    }
    if (ap_count > WIFI_SCANNER_MAX_AP) ap_count = WIFI_SCANNER_MAX_AP;

    wifi_ap_record_t *ap_records = calloc(ap_count, sizeof(wifi_ap_record_t));
    if (!ap_records) return ESP_ERR_NO_MEM;

    ESP_ERROR_CHECK(esp_wifi_scan_get_ap_records(&ap_count, ap_records));

    result->records  = calloc(ap_count, sizeof(wifi_scan_record_t));
    result->capacity = ap_count;
    if (!result->records) { free(ap_records); return ESP_ERR_NO_MEM; }

    for (uint16_t i = 0; i < ap_count; i++) {
        wifi_scan_record_t *rec = &result->records[i];
        memcpy(rec->ssid,  ap_records[i].ssid,  sizeof(ap_records[i].ssid));
        memcpy(rec->bssid, ap_records[i].bssid, sizeof(ap_records[i].bssid));
        rec->rssi       = ap_records[i].rssi;
        rec->rssi_avg   = ap_records[i].rssi;
        rec->channel    = ap_records[i].primary;
        rec->authmode   = ap_records[i].authmode;
        rec->phy_11b    = ap_records[i].phy_11b;
        rec->phy_11g    = ap_records[i].phy_11g;
        rec->phy_11n    = ap_records[i].phy_11n;
        rec->wps        = ap_records[i].wps;
        rec->round_count = 1;
        rec->is_campus   = wifi_scanner_is_campus_ap((const char *)ap_records[i].ssid);
    }
    result->count = ap_count;

    /* 统计校园网 AP */
    result->campus_count = 0;
    for (uint16_t i = 0; i < ap_count; i++) {
        if (result->records[i].is_campus) result->campus_count++;
    }
    free(ap_records);

    /* 排序 + 信道分析 */
    qsort(result->records, result->count, sizeof(wifi_scan_record_t), rssi_cmp_desc);
    wifi_scanner_analyze_channels(result);

    return ESP_OK;
}

/* ═══════════════════════════════════════════════════════
 *  多轮扫描（RSSI 均值）
 * ═══════════════════════════════════════════════════════ */

esp_err_t wifi_scanner_scan_multi(wifi_scan_result_t *result,
                                  uint8_t rounds, uint32_t interval_ms)
{
    if (!result || rounds == 0) return ESP_ERR_INVALID_ARG;
    if (rounds > 10) rounds = 10;

    memset(result, 0, sizeof(*result));

    /* 第一轮 */
    ESP_LOGI(TAG, "多轮扫描 1/%u ...", rounds);
    esp_err_t ret = wifi_scanner_scan(result, 0);
    if (ret != ESP_OK) return ret;

    /* 扩容到最大上限，为后续轮次新发现的 AP 预留空间 */
    if (result->capacity < WIFI_SCANNER_MAX_AP) {
        wifi_scan_record_t *expanded = realloc(result->records,
            WIFI_SCANNER_MAX_AP * sizeof(wifi_scan_record_t));
        if (expanded) {
            result->records  = expanded;
            result->capacity = WIFI_SCANNER_MAX_AP;
        }
    }

    /* 后续轮次，合并 RSSI 均值 */
    for (uint8_t r = 1; r < rounds; r++) {
        vTaskDelay(pdMS_TO_TICKS(interval_ms));

        ESP_LOGI(TAG, "多轮扫描 %u/%u ...", r + 1, rounds);

        wifi_scan_result_t round_result;
        ret = wifi_scanner_scan(&round_result, 0);
        if (ret != ESP_OK) continue;

        /* 与已有记录按 BSSID 匹配合并 */
        for (uint16_t i = 0; i < round_result.count; i++) {
            wifi_scan_record_t *nr = &round_result.records[i];
            bool found = false;

            for (uint16_t j = 0; j < result->count; j++) {
                wifi_scan_record_t *er = &result->records[j];
                if (bssid_eq(nr->bssid, er->bssid)) {
                    /* 算术平均 */
                    er->rssi_avg = (er->rssi_avg * er->round_count + nr->rssi)
                                   / (er->round_count + 1);
                    er->rssi      = nr->rssi; /* 最新一轮值 */
                    er->round_count++;
                    found = true;
                    break;
                }
            }

            if (!found && result->count < result->capacity) {
                /* 新增 AP */
                memcpy(&result->records[result->count], nr, sizeof(*nr));
                result->records[result->count].round_count = 1;
                result->count++;
            }
        }
        wifi_scanner_free_result(&round_result);
    }

    /* 用均值重排 */
    for (uint16_t i = 0; i < result->count; i++) {
        result->records[i].rssi = result->records[i].rssi_avg;
    }
    qsort(result->records, result->count, sizeof(wifi_scan_record_t), rssi_cmp_desc);
    wifi_scanner_analyze_channels(result);

    ESP_LOGI(TAG, "多轮扫描完成: %u 轮, %u 个唯一 AP", rounds, result->count);
    return ESP_OK;
}

/* ═══════════════════════════════════════════════════════
 *  信道分析
 * ═══════════════════════════════════════════════════════ */

void wifi_scanner_analyze_channels(wifi_scan_result_t *result)
{
    if (!result || !result->records) return;

    memset(result->channel_stats, 0, sizeof(result->channel_stats));

    for (uint16_t i = 0; i < result->count; i++) {
        wifi_scan_record_t *r = &result->records[i];
        if (r->channel < 1 || r->channel >= WIFI_SCANNER_CHANNEL_COUNT) continue;

        wifi_channel_stat_t *cs = &result->channel_stats[r->channel];
        cs->channel = r->channel;

        if (cs->ap_count == 0) {
            cs->rssi_min = r->rssi;
            cs->rssi_max = r->rssi;
        } else {
            if (r->rssi > cs->rssi_max) cs->rssi_max = r->rssi; /* 最强 */
            if (r->rssi < cs->rssi_min) cs->rssi_min = r->rssi; /* 最弱 */
        }
        cs->rssi_avg = (cs->rssi_avg * cs->ap_count + r->rssi) / (cs->ap_count + 1);
        cs->ap_count++;
    }

    /* 计算同信道重叠 & 拥挤度 */
    for (uint8_t ch = 1; ch < WIFI_SCANNER_CHANNEL_COUNT; ch++) {
        wifi_channel_stat_t *cs = &result->channel_stats[ch];
        if (cs->ap_count < 2) {
            cs->congestion_score = cs->ap_count > 0 ? 10 : 0;
            continue;
        }

        /* 遍历信道内所有 AP 对 */
        for (uint16_t i = 0; i < result->count; i++) {
            if (result->records[i].channel != ch) continue;
            for (uint16_t j = i + 1; j < result->count; j++) {
                if (result->records[j].channel != ch) continue;
                int8_t rssi_diff = abs(result->records[i].rssi - result->records[j].rssi);
                if (rssi_diff < 15) {
                    cs->same_ch_overlap++;
                }
            }
        }

        /* 拥挤度 = 数量分 + 重叠分 */
        uint8_t num_score  = (cs->ap_count >= 8)  ? 60 :
                             (cs->ap_count >= 5)  ? 35 :
                             (cs->ap_count >= 3)  ? 15 : 5;
        uint8_t overlap_score = (cs->same_ch_overlap >= 10) ? 40 :
                                 (cs->same_ch_overlap >= 5)  ? 25 :
                                 (cs->same_ch_overlap >= 1)  ? 10 : 0;
        cs->congestion_score = (num_score + overlap_score > 100) ? 100 : num_score + overlap_score;
    }

    /* 重算校园网 AP 总数（多轮扫描后 is_campus 可能已更新） */
    result->campus_count = 0;
    for (uint16_t i = 0; i < result->count; i++) {
        if (result->records[i].is_campus) result->campus_count++;
    }
}

/* ═══════════════════════════════════════════════════════
 *  智能诊断
 * ═══════════════════════════════════════════════════════ */

void wifi_scanner_diagnose(const wifi_scan_result_t *result,
                           wifi_diagnosis_report_t *report)
{
    if (!result || !report) return;
    memset(report, 0, sizeof(*report));

#define ADD_DIAG(_type, _sev, _msg, _ch) do { \
    if (report->count < WIFI_DIAG_MAX) { \
        wifi_diagnosis_t *d = &report->items[report->count++]; \
        d->type = _type; d->severity = _sev; d->channel = _ch; \
        snprintf(d->message, sizeof(d->message), "%s", _msg); \
    } } while(0)

    /* 1. 弱覆盖检测 — 仅统计校园网 AP */
    int weak_total = 0, campus_total = 0;
    for (uint16_t i = 0; i < result->count; i++) {
        if (result->records[i].is_campus) {
            campus_total++;
            if (result->records[i].rssi < -70) weak_total++;
        }
    }
    if (campus_total >= 2 && weak_total >= 2 && weak_total > campus_total * 2 / 3) {
        char msg[160];
        snprintf(msg, sizeof(msg),
                 "校园网 %d/%d 个 AP 信号 < -70dBm，当前位置可能处于覆盖边缘",
                 weak_total, campus_total);
        ADD_DIAG(DIAG_WEAK_COVERAGE, 2, msg, 0);
    } else if (campus_total >= 2 && weak_total > campus_total / 3) {
        char msg[160];
        snprintf(msg, sizeof(msg),
                 "校园网 %d/%d 个 AP 信号偏弱，建议重点关注教学楼角落/宿舍楼远端覆盖",
                 weak_total, campus_total);
        ADD_DIAG(DIAG_WEAK_COVERAGE, 1, msg, 0);
    }

    /* 2. 信道拥挤度检测 — 仅校园网 AP */
    if (result->campus_count == 0) goto skip_campus_diag;

    for (uint8_t ch = 1; ch < WIFI_SCANNER_CHANNEL_COUNT; ch++) {
        /* 统计该信道校园网 AP 数量 */
        uint16_t campus_ch_count = 0;
        for (uint16_t i = 0; i < result->count; i++) {
            if (result->records[i].channel == ch && result->records[i].is_campus)
                campus_ch_count++;
        }
        if (campus_ch_count >= 6) {
            char msg[200];
            snprintf(msg, sizeof(msg),
                     "信道 %u 校园网AP=%u 个，同频干扰概率高；建议部分迁移", ch, campus_ch_count);
            ADD_DIAG(DIAG_CHANNEL_CONGESTION, 2, msg, ch);
        } else if (campus_ch_count >= 4) {
            char msg[200];
            snprintf(msg, sizeof(msg),
                     "信道 %u 校园网AP=%u 个，建议持续关注", ch, campus_ch_count);
            ADD_DIAG(DIAG_CHANNEL_CONGESTION, 1, msg, ch);
        }
    }

    /* 3. 同频干扰簇 — 按 RSSI 相似度聚类，每簇一条告警 */
    {
        bool visited[WIFI_SCANNER_MAX_AP] = {false};

        for (uint8_t ch = 1; ch < WIFI_SCANNER_CHANNEL_COUNT; ch++) {

            /* 收集该信道所有校园网 AP 的索引 */
            uint16_t ch_aps[WIFI_SCANNER_MAX_AP];
            uint16_t ch_count = 0;
            for (uint16_t i = 0; i < result->count; i++) {
                if (result->records[i].channel == ch &&
                    result->records[i].is_campus &&
                    !visited[i]) {
                    ch_aps[ch_count++] = i;
                }
            }
            if (ch_count < 2) continue;

            /* 对该信道校园网 AP 做连通分量聚类 */
            for (uint16_t ci = 0; ci < ch_count; ci++) {
                uint16_t seed = ch_aps[ci];
                if (visited[seed]) continue;

                /* 从 seed 出发 BFS，收集 RSSI 差 < 10dB 的邻居 */
                uint16_t cluster[WIFI_SCANNER_MAX_AP];
                uint16_t c_size = 0;
                cluster[c_size++] = seed;
                visited[seed] = true;
                int8_t c_rssi_min = result->records[seed].rssi;
                int8_t c_rssi_max = result->records[seed].rssi;

                /* 简单扩张：遍历所有未访问的同信道校园 AP */
                for (uint16_t cj = 0; cj < ch_count; cj++) {
                    uint16_t cand = ch_aps[cj];
                    if (visited[cand]) continue;

                    /* 检查 cand 是否与簇内任一成员接近 */
                    bool near = false;
                    for (uint16_t ck = 0; ck < c_size; ck++) {
                        if (abs(result->records[cluster[ck]].rssi -
                                result->records[cand].rssi) < 10) {
                            near = true;
                            break;
                        }
                    }
                    if (near) {
                        cluster[c_size++] = cand;
                        visited[cand] = true;
                        if (result->records[cand].rssi > c_rssi_min)
                            c_rssi_min = result->records[cand].rssi;
                        if (result->records[cand].rssi < c_rssi_max)
                            c_rssi_max = result->records[cand].rssi;
                    }
                }

                /* 生成簇报告 */
                if (c_size >= 2) {
                    int8_t spread = c_rssi_min - c_rssi_max;
                    uint8_t sev = (spread < 5 && c_rssi_min > -55) ? 2 : 1;

                    /* 列出 SSID 摘要 */
                    char members[120];
                    int off = snprintf(members, sizeof(members),
                                       "CH%u %uAP:", ch, c_size);
                    for (uint16_t ck = 0; ck < c_size && ck < 4; ck++) {
                        const char *nm = result->records[cluster[ck]].ssid[0]
                            ? (const char*)result->records[cluster[ck]].ssid : "?";
                        off += snprintf(members + off, sizeof(members) - off,
                                        "%s%s(%d)",
                                        ck > 0 ? "," : "", nm,
                                        result->records[cluster[ck]].rssi);
                    }
                    if (c_size > 4) {
                        snprintf(members + off, sizeof(members) - off,
                                 " +%u个", c_size - 4);
                    }
                    char msg[256];
                    const char *advice = (spread < 5 && c_rssi_min > -55)
                        ? "->严重干扰,建议优化信道"
                        : "->关注";
                    snprintf(msg, sizeof(msg),
                             "%s %ddB %s", members, spread, advice);
                    ADD_DIAG(DIAG_COCHANNEL_INTERFERENCE, sev, msg, ch);
                }
            }
        }
    }

    /* 4. 信道负载不均 — 仅校园网 AP，需至少 2 条活跃信道 */
    {
        uint8_t max_ch = 0, min_ch = 0;
        uint16_t max_cnt = 0, min_cnt = UINT16_MAX;
        uint8_t active_channels = 0;  /* 有校园网 AP 的信道数 */
        for (uint8_t ch = 1; ch < WIFI_SCANNER_CHANNEL_COUNT; ch++) {
            uint16_t campus_ch_cnt = 0;
            for (uint16_t i = 0; i < result->count; i++) {
                if (result->records[i].channel == ch && result->records[i].is_campus)
                    campus_ch_cnt++;
            }
            if (campus_ch_cnt > 0) {
                active_channels++;
                if (campus_ch_cnt > max_cnt) { max_cnt = campus_ch_cnt; max_ch = ch; }
                if (campus_ch_cnt < min_cnt) { min_cnt = campus_ch_cnt; min_ch = ch; }
            }
        }
        if (active_channels >= 2 && max_cnt > 0 && min_cnt > 0 && (max_cnt - min_cnt) >= 3) {
            char msg[128];
            snprintf(msg, sizeof(msg),
                     "校园网信道负载不均: CH%u 有 %u 个AP, 建议迁移至 CH%u (仅 %u 个)",
                     max_ch, max_cnt, min_ch, min_cnt);
            ADD_DIAG(DIAG_IMBALANCE, 1, msg, max_ch);
        }
    }

skip_campus_diag:
    ;

#undef ADD_DIAG
}

/* ═══════════════════════════════════════════════════════
 *  完整报告日志
 * ═══════════════════════════════════════════════════════ */

void wifi_scanner_log_report(const wifi_scan_result_t *result,
                             const wifi_diagnosis_report_t *report)
{
    if (!result) return;

    /* ── AP 列表 ── */
    ESP_LOGI(TAG, "╔══════════════ Wi-Fi 扫描报告 ═══════════════╗");
    ESP_LOGI(TAG, "║  校园网: %u | 全部: %u | 时间: %llu ms",
             result->campus_count, result->count, result->timestamp_ms);
    ESP_LOGI(TAG, "╠══════════════════════════════════════════════╣");

    for (uint16_t i = 0; i < result->count && i < 30; i++) {
        const wifi_scan_record_t *r = &result->records[i];
        char rssi_str[20];
        if (r->round_count > 1) {
            snprintf(rssi_str, sizeof(rssi_str), "%d(x%d)", r->rssi_avg, r->round_count);
        } else {
            snprintf(rssi_str, sizeof(rssi_str), "%d", r->rssi);
        }
        ESP_LOGI(TAG, "║ [%2u] CH=%-2u RSSI=%-7s %-4s %s%s",
                 i + 1, r->channel, rssi_str,
                 wifi_scanner_rssi_to_level(r->rssi),
                 r->is_campus ? "*" : " ",
                 r->ssid[0] ? (const char*)r->ssid : "<隐藏>");
    }
    if (result->count > 30) {
        ESP_LOGI(TAG, "║ ... 还有 %u 个 AP 未列出", result->count - 30);
    }
    ESP_LOGI(TAG, "╠══════════════════════════════════════════════╣");

    /* ── 信道分析 ── */
    ESP_LOGI(TAG, "║  信道分析:");
    for (uint8_t ch = 1; ch < WIFI_SCANNER_CHANNEL_COUNT; ch++) {
        const wifi_channel_stat_t *cs = &result->channel_stats[ch];
        if (cs->ap_count == 0) continue;

        char bar[21];
        uint8_t bar_len = cs->congestion_score / 5;
        if (bar_len > 20) bar_len = 20;
        memset(bar, (cs->congestion_score >= 70) ? '#' :
                    (cs->congestion_score >= 40) ? '*' : '-', bar_len);
        bar[bar_len] = '\0';

        ESP_LOGI(TAG, "║   CH%-2u: %2u AP | 拥挤度 %3u | %s",
                 ch, cs->ap_count, cs->congestion_score, bar);
    }
    ESP_LOGI(TAG, "╠══════════════════════════════════════════════╣");

    /* ── 诊断（使用 main.c 传来的诊断报告，避免重复计算） ── */
    if (report) {
        ESP_LOGI(TAG, "║  智能诊断 (%u 条):", report->count);
        if (report->count == 0) {
            ESP_LOGI(TAG, "║   ✅ 未检测到明显问题，网络状态良好");
        } else {
            for (uint8_t i = 0; i < report->count; i++) {
                const wifi_diagnosis_t *d = &report->items[i];
                ESP_LOGI(TAG, "║   %s %s: %s",
                         severity_icon(d->severity), diag_type_str(d->type), d->message);
            }
        }
    }
    ESP_LOGI(TAG, "╚══════════════════════════════════════════════╝");
}

/* ═══════════════════════════════════════════════════════
 *  Ping 闭环验证
 * ═══════════════════════════════════════════════════════ */

static void on_ping_success(esp_ping_handle_t hdl, void *args)
{
    ping_ctx_t *ctx = (ping_ctx_t *)args;
    uint32_t rtt;
    esp_ping_get_profile(hdl, ESP_PING_PROF_TIMEGAP, &rtt, sizeof(rtt));
    ctx->result->received++;
    ctx->rtt_sum += (uint16_t)rtt;
    if (ctx->result->rtt_min_ms == 0 || rtt < ctx->result->rtt_min_ms)
        ctx->result->rtt_min_ms = (uint16_t)rtt;
    if (rtt > ctx->result->rtt_max_ms)
        ctx->result->rtt_max_ms = (uint16_t)rtt;
}

static void on_ping_timeout(esp_ping_handle_t hdl, void *args)
{
    /* 单次超时，不处理，等 on_ping_end 统计 */
}

static void on_ping_end(esp_ping_handle_t hdl, void *args)
{
    ping_ctx_t *ctx = (ping_ctx_t *)args;

    uint32_t sent = 0, recv = 0;
    esp_ping_get_profile(hdl, ESP_PING_PROF_REQUEST, &sent, sizeof(sent));
    esp_ping_get_profile(hdl, ESP_PING_PROF_REPLY,   &recv, sizeof(recv));

    ctx->result->sent     = (uint8_t)sent;
    ctx->result->received = (uint8_t)recv;

    if (sent > 0) {
        ctx->result->loss_percent =
            (uint8_t)(100 - (recv * 100 / sent));
    }
    if (recv > 0) {
        ctx->result->rtt_avg_ms = ctx->rtt_sum / (uint16_t)recv;
        ctx->result->success    = true;
    }

    xEventGroupSetBits(ctx->eg, PING_DONE_BIT);
}

esp_err_t wifi_scanner_ping_verify(const char *ssid, const uint8_t *bssid,
                                   uint8_t channel, uint8_t count_,
                                   wifi_ping_result_t *result)
{
    if (!ssid || !result) return ESP_ERR_INVALID_ARG;
    if (count_ == 0) count_ = 5;

    memset(result, 0, sizeof(*result));

    /* ── 1. 保存当前 WiFi 配置 ── */
    wifi_config_t saved_cfg = {0};
    bool had_connection = false;
    if (esp_wifi_get_config(WIFI_IF_STA, &saved_cfg) == ESP_OK
        && saved_cfg.sta.ssid[0] != '\0') {
        had_connection = true;
        ESP_LOGI(TAG, "暂存当前 WiFi: %s", saved_cfg.sta.ssid);
    }

    /* ── 2. 断开当前连接 ── */
    esp_wifi_disconnect();
    vTaskDelay(pdMS_TO_TICKS(500));
    xEventGroupClearBits(s_scan_event_group, CONNECTED_BIT | PING_DONE_BIT);

    /* ── 3. 连接到目标 AP ── */
    wifi_config_t wifi_cfg = {0};
    strncpy((char *)wifi_cfg.sta.ssid, ssid, sizeof(wifi_cfg.sta.ssid) - 1);
    if (bssid) {
        wifi_cfg.sta.bssid_set = 1;
        memcpy(wifi_cfg.sta.bssid, bssid, 6);
    }
    wifi_cfg.sta.channel = channel;

    ESP_LOGI(TAG, "验证: 连接 %s CH=%u ...", ssid, channel);

    esp_err_t ret = esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "WiFi 配置失败: %s", esp_err_to_name(ret));
        goto restore;
    }

    ret = esp_wifi_connect();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "连接失败: %s", esp_err_to_name(ret));
        goto restore;
    }

    /* ── 4. 等待连接 + DHCP ── */
    EventBits_t bits = xEventGroupWaitBits(
        s_scan_event_group, CONNECTED_BIT,
        pdTRUE, pdFALSE, pdMS_TO_TICKS(15000));

    if (!(bits & CONNECTED_BIT)) {
        ESP_LOGW(TAG, "WiFi 连接超时");
        goto restore;
    }

    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip_info;
    int dhcp_retries = 20;
    while (dhcp_retries-- > 0) {
        esp_netif_get_ip_info(netif, &ip_info);
        if (ip_info.ip.addr != 0) break;
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    if (ip_info.ip.addr == 0) {
        ESP_LOGW(TAG, "DHCP 超时，无 IP");
        goto restore;
    }

    /* ── 5. 执行 Ping ── */
    {
        esp_ping_config_t ping_cfg = ESP_PING_DEFAULT_CONFIG();
        ip_addr_copy_from_ip4(ping_cfg.target_addr, ip_info.gw);
        ping_cfg.count       = count_;
        ping_cfg.interval_ms = 200;
        ping_cfg.timeout_ms  = 2000;

        ping_ctx_t ctx = {
            .result  = result,
            .rtt_sum = 0,
            .count   = count_,
            .eg      = s_scan_event_group,
        };

        esp_ping_callbacks_t cbs = {
            .cb_args         = &ctx,
            .on_ping_success = on_ping_success,
            .on_ping_timeout = on_ping_timeout,
            .on_ping_end     = on_ping_end,
        };

        ESP_LOGI(TAG, "Ping 网关 " IPSTR " (%u 次)...", IP2STR(&ip_info.gw), count_);

        esp_ping_handle_t ping_hdl = NULL;
        ret = esp_ping_new_session(&ping_cfg, &cbs, &ping_hdl);
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "Ping 创建失败: %s", esp_err_to_name(ret));
            goto restore;
        }

        esp_ping_start(ping_hdl);

        bits = xEventGroupWaitBits(s_scan_event_group, PING_DONE_BIT,
                                   pdTRUE, pdFALSE,
                                   pdMS_TO_TICKS((uint32_t)count_ * 2500 + 5000));

        esp_ping_stop(ping_hdl);
        esp_ping_delete_session(ping_hdl);

        if (!(bits & PING_DONE_BIT)) {
            result->loss_percent = 100;
        }
    }

    ESP_LOGI(TAG, "验证结果: 丢包=%u%% avg_rtt=%u ms min=%u max=%u",
             result->loss_percent, result->rtt_avg_ms,
             result->rtt_min_ms, result->rtt_max_ms);

restore:
    /* ── 6. 恢复原 WiFi 连接 ── */
    esp_wifi_disconnect();
    vTaskDelay(pdMS_TO_TICKS(500));

    if (had_connection) {
        ESP_LOGI(TAG, "恢复 WiFi: %s", saved_cfg.sta.ssid);
        esp_wifi_set_config(WIFI_IF_STA, &saved_cfg);
        esp_wifi_connect();
        /* 不等待连接完成，由 MQTT 层自动重连 */
    }

    return (ret == ESP_OK && result->success) ? ESP_OK : ret;
}

/* ═══════════════════════════════════════════════════════
 *  JSON 序列化
 * ═══════════════════════════════════════════════════════ */

char *wifi_scanner_to_json(const wifi_scan_result_t *result,
                           const wifi_diagnosis_report_t *report,
                           const float *temp_c,
                           const float *hum_pct)
{
    cJSON *root = cJSON_CreateObject();
    if (!root) return NULL;

    cJSON_AddNumberToObject(root, "total_ap", result->count);
    cJSON_AddNumberToObject(root, "campus_ap", result->campus_count);
    cJSON_AddNumberToObject(root, "timestamp", (double)result->timestamp_ms);

    /* ── SHT30 温湿度 ── */
    if (temp_c && hum_pct) {
        cJSON *env = cJSON_AddObjectToObject(root, "environment");
        cJSON_AddNumberToObject(env, "temperature", *temp_c);
        cJSON_AddNumberToObject(env, "humidity", *hum_pct);
    }

    /* AP 列表 — 校园网 AP 全部包含，非校园网取前 20 */
    cJSON *aps = cJSON_AddArrayToObject(root, "aps");
    uint16_t non_campus_sent = 0;
    for (uint16_t i = 0; i < result->count; i++) {
        const wifi_scan_record_t *r = &result->records[i];
        if (!r->is_campus && non_campus_sent >= 20) continue;
        cJSON *ap = cJSON_CreateObject();
        cJSON_AddStringToObject(ap, "ssid",
            r->ssid[0] ? (const char*)r->ssid : "<隐藏>");
        cJSON_AddNumberToObject(ap, "rssi", r->rssi);
        cJSON_AddNumberToObject(ap, "channel", r->channel);
        cJSON_AddStringToObject(ap, "level", wifi_scanner_rssi_to_level(r->rssi));
        cJSON_AddBoolToObject(ap, "campus", r->is_campus);
        cJSON_AddItemToArray(aps, ap);
        if (!r->is_campus) non_campus_sent++;
    }

    /* 信道统计 */
    cJSON *chs = cJSON_AddArrayToObject(root, "channels");
    for (uint8_t ch = 1; ch < WIFI_SCANNER_CHANNEL_COUNT; ch++) {
        const wifi_channel_stat_t *cs = &result->channel_stats[ch];
        if (cs->ap_count == 0) continue;
        cJSON *cj = cJSON_CreateObject();
        cJSON_AddNumberToObject(cj, "channel", ch);
        cJSON_AddNumberToObject(cj, "ap_count", cs->ap_count);
        cJSON_AddNumberToObject(cj, "congestion",
            cs->congestion_score > 100 ? 100 : cs->congestion_score);
        cJSON_AddItemToArray(chs, cj);
    }

    /* 诊断 */
    if (report && report->count > 0) {
        cJSON *diags = cJSON_AddArrayToObject(root, "diagnosis");
        for (uint8_t i = 0; i < report->count; i++) {
            cJSON *d = cJSON_CreateObject();
            cJSON_AddStringToObject(d, "type",
                report->items[i].type == DIAG_WEAK_COVERAGE ? "弱覆盖" :
                report->items[i].type == DIAG_CHANNEL_CONGESTION ? "信道拥挤" :
                report->items[i].type == DIAG_COCHANNEL_INTERFERENCE ? "同频干扰" :
                "负载不均");
            cJSON_AddStringToObject(d, "severity",
                report->items[i].severity == 2 ? "警告" :
                report->items[i].severity == 1 ? "关注" : "提示");
            cJSON_AddStringToObject(d, "message", report->items[i].message);
            cJSON_AddNumberToObject(d, "channel", report->items[i].channel);
            cJSON_AddItemToArray(diags, d);
        }
    }

    char *json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return json_str;
}

/* ═══════════════════════════════════════════════════════
 *  释放
 * ═══════════════════════════════════════════════════════ */

void wifi_scanner_free_result(wifi_scan_result_t *result)
{
    if (result && result->records) {
        free(result->records);
        result->records  = NULL;
        result->count    = 0;
        result->capacity = 0;
    }
}
