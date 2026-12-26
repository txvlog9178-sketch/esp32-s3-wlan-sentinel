#include "mqtt_handler.h"

#include <string.h>
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "mqtt_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

static const char *TAG = "mqtt";

#define WIFI_CONNECTED_BIT BIT0
#define MQTT_CONNECTED_BIT BIT1

static EventGroupHandle_t s_mqtt_events;
static esp_mqtt_client_handle_t s_mqtt_client;
static bool s_mqtt_connected;

/* ─── 命令缓冲区 ─── */
static char s_cmd_buf[4][32];
static uint8_t s_cmd_head = 0, s_cmd_tail = 0, s_cmd_cnt = 0;

/* ─── MQTT 事件回调 ─── */

static void mqtt_event_handler(void *arg, esp_event_base_t base,
                                int32_t event_id, void *event_data)
{
    switch (event_id) {
    case MQTT_EVENT_CONNECTED:
        ESP_LOGI(TAG, "MQTT Broker 已连接");
        s_mqtt_connected = true;
        xEventGroupSetBits(s_mqtt_events, MQTT_CONNECTED_BIT);
        break;
    case MQTT_EVENT_DISCONNECTED:
        ESP_LOGW(TAG, "MQTT 断开，自动重连中");
        s_mqtt_connected = false;
        break;
    case MQTT_EVENT_ERROR:
        ESP_LOGE(TAG, "MQTT 错误");
        break;
    case MQTT_EVENT_DATA: {
        esp_mqtt_event_handle_t ev = (esp_mqtt_event_handle_t)event_data;
        if (ev->topic_len >= strlen(MQTT_TOPIC_CMD) &&
            strncmp(ev->topic, MQTT_TOPIC_CMD, ev->topic_len) == 0) {
            uint16_t len = ev->data_len < 31 ? ev->data_len : 31;
            memcpy(s_cmd_buf[s_cmd_tail], ev->data, len);
            s_cmd_buf[s_cmd_tail][len] = '\0';
            s_cmd_tail = (s_cmd_tail + 1) % 4;
            if (s_cmd_cnt < 4) s_cmd_cnt++; else s_cmd_head = (s_cmd_head + 1) % 4;
            ESP_LOGI(TAG, "收到指令: %s", s_cmd_buf[(s_cmd_tail - 1 + 4) % 4]);
        }
        break;
    }
    default:
        break;
    }
}

/* ─── WiFi 连接 ─── */

static void wifi_connect_handler(void *arg, esp_event_base_t base,
                                  int32_t event_id, void *event_data)
{
    xEventGroupSetBits(s_mqtt_events, WIFI_CONNECTED_BIT);
}

static void wifi_disconnect_handler(void *arg, esp_event_base_t base,
                                     int32_t event_id, void *event_data)
{
    xEventGroupClearBits(s_mqtt_events, WIFI_CONNECTED_BIT);
    ESP_LOGW(TAG, "WiFi 已断开，10s 后自动重连...");
    /* 延迟 10 秒重连，避免频繁重试 */
    vTaskDelay(pdMS_TO_TICKS(10000));
    ESP_LOGI(TAG, "尝试重连 WiFi...");
    esp_wifi_connect();
}

esp_err_t mqtt_wifi_connect(void)
{
    s_mqtt_events = xEventGroupCreate();
    if (!s_mqtt_events) return ESP_ERR_NO_MEM;

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, WIFI_EVENT_STA_CONNECTED,
        wifi_connect_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED,
        wifi_disconnect_handler, NULL, NULL));

    wifi_config_t wifi_cfg = {0};
    strncpy((char *)wifi_cfg.sta.ssid, WIFI_CONNECT_SSID,
            sizeof(wifi_cfg.sta.ssid) - 1);
    if (WIFI_CONNECT_PASS[0] != '\0') {
        strncpy((char *)wifi_cfg.sta.password, WIFI_CONNECT_PASS,
                sizeof(wifi_cfg.sta.password) - 1);
    }
    /* 不手动设置 authmode，让 ESP-IDF 根据密码自动检测 WPA/WPA2 */

    ESP_LOGI(TAG, "连接 WiFi: %s ...", WIFI_CONNECT_SSID);
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg));

    /* 尝试首次连接（失败不阻塞，断线回调会持续重连） */
    esp_err_t ret = esp_wifi_connect();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "WiFi 首次连接失败: %s，后台等待重连...",
                 esp_err_to_name(ret));
        return ESP_OK; /* 不阻塞，断线回调会自动重试 */
    }

    /* 等待首次连接完成（最多 20s） */
    EventBits_t bits = xEventGroupWaitBits(
        s_mqtt_events, WIFI_CONNECTED_BIT,
        pdFALSE, pdFALSE, pdMS_TO_TICKS(20000));

    if (!(bits & WIFI_CONNECTED_BIT)) {
        ESP_LOGW(TAG, "WiFi 首次连接超时，后台持续重连中...");
        return ESP_OK; /* 不阻塞，断线回调会自动重试 */
    }

    /* 轮询 DHCP */
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip_info;
    int retries = 20;
    while (retries-- > 0) {
        esp_netif_get_ip_info(netif, &ip_info);
        if (ip_info.ip.addr != 0) break;
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    if (ip_info.ip.addr == 0) {
        ESP_LOGW(TAG, "DHCP 超时");
    } else {
        ESP_LOGI(TAG, "WiFi 就绪: IP=" IPSTR, IP2STR(&ip_info.ip));
    }

    return ESP_OK;
}

/* ─── MQTT 客户端 ─── */

esp_err_t mqtt_client_start(void)
{
    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = MQTT_BROKER_URI,
        .credentials.username = (MQTT_USERNAME[0] != '\0') ? MQTT_USERNAME : NULL,
        .credentials.authentication.password = (MQTT_PASSWORD[0] != '\0') ? MQTT_PASSWORD : NULL,
    };

    s_mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
    if (!s_mqtt_client) {
        ESP_LOGE(TAG, "MQTT 客户端初始化失败");
        return ESP_FAIL;
    }

    esp_mqtt_client_register_event(s_mqtt_client,
        ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);

    esp_err_t ret = esp_mqtt_client_start(s_mqtt_client);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "MQTT 启动失败: %s", esp_err_to_name(ret));
        return ret;
    }

    EventBits_t bits = xEventGroupWaitBits(
        s_mqtt_events, MQTT_CONNECTED_BIT,
        pdFALSE, pdFALSE, pdMS_TO_TICKS(15000));

    if (!(bits & MQTT_CONNECTED_BIT)) {
        ESP_LOGW(TAG, "MQTT Broker 连接超时（离线运行）");
        return ESP_OK; /* 不阻止继续扫描 */
    }

    esp_mqtt_client_publish(s_mqtt_client, MQTT_TOPIC_STATUS,
                            "{\"status\":\"online\"}", 0, 1, 0);

    /* 订阅指令主题 */
    esp_mqtt_client_subscribe(s_mqtt_client, MQTT_TOPIC_CMD, 0);
    ESP_LOGI(TAG, "订阅指令主题: %s", MQTT_TOPIC_CMD);

    ESP_LOGI(TAG, "MQTT 客户端启动完成");
    return ESP_OK;
}

/* ─── 发布 ─── */

esp_err_t mqtt_publish_report(const char *json_payload)
{
    if (!s_mqtt_connected || !s_mqtt_client) {
        return ESP_ERR_INVALID_STATE;
    }

    int msg_id = esp_mqtt_client_publish(
        s_mqtt_client, MQTT_TOPIC_REPORT,
        json_payload, 0, 1, 0);

    if (msg_id < 0) {
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "MQTT 已上报 (%d bytes)", (int)strlen(json_payload));
    return ESP_OK;
}

bool mqtt_is_connected(void)
{
    return s_mqtt_connected;
}

bool wifi_is_connected(void)
{
    EventBits_t bits = xEventGroupGetBits(s_mqtt_events);
    return (bits & WIFI_CONNECTED_BIT) != 0;
}

char *mqtt_get_command(void)
{
    if (s_cmd_cnt == 0) return NULL;
    char *cmd = s_cmd_buf[s_cmd_head];
    s_cmd_head = (s_cmd_head + 1) % 4;
    s_cmd_cnt--;
    return cmd;
}
