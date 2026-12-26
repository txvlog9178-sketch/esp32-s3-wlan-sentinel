#ifndef __I2C_INIT_H__
#define __I2C_INIT_H__

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "driver/i2c.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// ------------------------------------------------------------------
// 硬件引脚及参数配置 (方便统一修改)
// ------------------------------------------------------------------
#define I2C_MASTER_SDA_IO           4       // SDA 引脚编号 (根据实际接线修改)
#define I2C_MASTER_SCL_IO           5       // SCL 引脚编号 (根据实际接线修改)
#define I2C_MASTER_NUM              I2C_NUM_0 // 使用 I2C 端口 0
#define I2C_MASTER_FREQ_HZ          50000   // I2C 通信频率 (50kHz, 提高容错)
#define I2C_MASTER_TIMEOUT_MS       100     // I2C 超时时间 (ms)

#ifdef __cplusplus
extern "C" {
#endif

// ------------------------------------------------------------------
// 函数声明
// ------------------------------------------------------------------

/**
 * @brief 初始化硬件 I2C 主机
 * @return esp_err_t 返回 ESP_OK 表示初始化成功，其他表示失败
 */
esp_err_t i2c_master_init(void);

/**
 * @brief 通过 I2C 向设备发送数据 (带超时)
 * @param dev_addr  7位 I2C 设备地址
 * @param data      数据缓冲区指针
 * @param len       数据长度
 * @param timeout_ms 超时时间 (ms)
 * @return true: 发送成功  false: 发送失败 (NACK 或超时)
 */
bool i2c_send_bytes(uint8_t dev_addr, uint8_t *data, size_t len, uint32_t timeout_ms);

/**
 * @brief 通过 I2C 从设备接收数据 (带超时)
 * @param dev_addr  7位 I2C 设备地址
 * @param data      数据缓冲区指针
 * @param len       要读取的数据长度
 * @param timeout_ms 超时时间 (ms)
 * @return true: 接收成功  false: 接收失败 (超时)
 */
bool i2c_recv_bytes(uint8_t dev_addr, uint8_t *data, size_t len, uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif

#endif /* __I2C_INIT_H__ */
