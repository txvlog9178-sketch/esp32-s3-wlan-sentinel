// i2c_init.c
#include "i2c_init.h"
#include "esp_log.h"

#define I2C_MASTER_TX_BUF_DISABLE   0
#define I2C_MASTER_RX_BUF_DISABLE   0

static const char *TAG = "I2C_INIT";

esp_err_t i2c_master_init(void) {
    i2c_config_t conf = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = I2C_MASTER_SDA_IO,
        .scl_io_num = I2C_MASTER_SCL_IO,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = I2C_MASTER_FREQ_HZ,
    };

    esp_err_t err = i2c_param_config(I2C_MASTER_NUM, &conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2C 参数配置失败");
        return err;
    }

    err = i2c_driver_install(I2C_MASTER_NUM, conf.mode, I2C_MASTER_RX_BUF_DISABLE, I2C_MASTER_TX_BUF_DISABLE, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2C 驱动安装失败");
        return err;
    }

    ESP_LOGI(TAG, "硬件 I2C 初始化成功!");
    return ESP_OK;
}

bool i2c_send_bytes(uint8_t dev_addr, uint8_t *data, size_t len, uint32_t timeout_ms) {
    esp_err_t err = i2c_master_write_to_device(I2C_MASTER_NUM, dev_addr, data, len,
                                                pdMS_TO_TICKS(timeout_ms));
    if (err != ESP_OK) {
        ESP_LOGD(TAG, "I2C 发送失败: addr=0x%02X, err=%d", dev_addr, err);
        return false;
    }
    return true;
}

bool i2c_recv_bytes(uint8_t dev_addr, uint8_t *data, size_t len, uint32_t timeout_ms) {
    esp_err_t err = i2c_master_read_from_device(I2C_MASTER_NUM, dev_addr, data, len,
                                                 pdMS_TO_TICKS(timeout_ms));
    if (err != ESP_OK) {
        ESP_LOGD(TAG, "I2C 接收失败: addr=0x%02X, err=%d", dev_addr, err);
        return false;
    }
    return true;
}
