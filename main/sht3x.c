#include "sht3x.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "SHT3X";

//-- Defines ------------------------------------------------------------------
// Generator polynomial for CRC
#define POLYNOMIAL  0x131 // P(x) = x^8 + x^5 + x^4 + 1 = 100110001

//=============================================================================
//-- Global variables ---------------------------------------------------------
static u8t _i2cAddress; // I2C Address

//-- Static function prototypes -----------------------------------------------
static etError SHT3X_WriteAlertLimitData(ft humidity, ft temperature);
static etError SHT3X_ReadAlertLimitData(ft* humidity, ft* temperature);
static etError SHT3X_WriteCommand(etCommands command);
static etError SHT3X_Read2BytesAndCrc(u16t* data, etI2cAck finaleAckNack,
                                       u8t timeout);
static etError SHT3X_Write2BytesAndCrc(u16t data);
static u8t SHT3X_CalcCrc(u8t data[], u8t nbrOfBytes);
static etError SHT3X_CheckCrc(u8t data[], u8t nbrOfBytes, u8t checksum);
static ft SHT3X_CalcTemperature(u16t rawValue);
static ft SHT3X_CalcHumidity(u16t rawValue);
static u16t SHT3X_CalcRawTemperature(ft temperature);
static u16t SHT3X_CalcRawHumidity(ft humidity);

//=============================================================================
// 内部辅助: 发送命令 (2字节) 到 SHT30
// ESP-IDF 硬件 I2C 自动处理 Start/Stop，一次调用完成整个写操作
//-----------------------------------------------------------------------------
static etError SHT3X_WriteCommand(etCommands command)
{
    uint8_t cmd[2];
    cmd[0] = command >> 8;
    cmd[1] = command & 0xFF;

    if (i2c_send_bytes(_i2cAddress, cmd, 2, I2C_MASTER_TIMEOUT_MS))
        return NO_ERROR;
    else
        return ACK_ERROR;
}

//=============================================================================
// 内部辅助: 读取2字节 + CRC校验
//-----------------------------------------------------------------------------
static etError SHT3X_Read2BytesAndCrc(u16t* data, etI2cAck finaleAckNack,
                                       u8t timeout)
{
    uint8_t buf[3];
    uint32_t ms = (timeout > 0) ? timeout : I2C_MASTER_TIMEOUT_MS;

    if (!i2c_recv_bytes(_i2cAddress, buf, 3, ms))
        return ACK_ERROR;

    // 校验 CRC
    etError err = SHT3X_CheckCrc(buf, 2, buf[2]);
    if (err != NO_ERROR) return err;

    // 合并两个字节为 16-bit
    *data = ((u16t)buf[0] << 8) | buf[1];
    return NO_ERROR;
}

//=============================================================================
// 内部辅助: 写入2字节 + CRC校验
//-----------------------------------------------------------------------------
static etError SHT3X_Write2BytesAndCrc(u16t data)
{
    uint8_t buf[3];
    buf[0] = data >> 8;
    buf[1] = data & 0xFF;
    buf[2] = SHT3X_CalcCrc(buf, 2);

    if (i2c_send_bytes(_i2cAddress, buf, 3, I2C_MASTER_TIMEOUT_MS))
        return NO_ERROR;
    else
        return ACK_ERROR;
}

//=============================================================================
// 内部辅助: 写入告警限值数据 (4字节中的2字节，带CRC)
//-----------------------------------------------------------------------------
static etError SHT3X_WriteAlertLimitData(ft humidity, ft temperature)
{
    etError error;
    i16t rawHumidity;
    i16t rawTemperature;

    if ((humidity < 0.0f) || (humidity > 100.0f)
        || (temperature < -45.0f) || (temperature > 130.0f))
    {
        error = PARM_ERROR;
    }
    else
    {
        rawHumidity    = SHT3X_CalcRawHumidity(humidity);
        rawTemperature = SHT3X_CalcRawTemperature(temperature);

        error = SHT3X_Write2BytesAndCrc((rawHumidity & 0xFE00)
                                        | ((rawTemperature >> 7) & 0x001FF));
    }
    return error;
}

//=============================================================================
// 内部辅助: 读取告警限值数据
//-----------------------------------------------------------------------------
static etError SHT3X_ReadAlertLimitData(ft* humidity, ft* temperature)
{
    etError error;
    u16t    data;

    error = SHT3X_Read2BytesAndCrc(&data, NACK, 0);
    if (error == NO_ERROR)
    {
        *humidity    = SHT3X_CalcHumidity(data & 0xFE00);
        *temperature = SHT3X_CalcTemperature(data << 7);
    }
    return error;
}

//=============================================================================
// 初始化 SHT30 传感器
// ESP32 版本: I2C 初始化已在外部完成 (i2c_master_init),
// 这里只配置可选的 GPIO 引脚并设置 I2C 地址
//-----------------------------------------------------------------------------
void SHT3X_Init(u8t i2cAddress)
{
    // 配置 Reset 引脚 (如果定义了有效的 GPIO)
#if SHT30_RESET_GPIO != GPIO_NUM_NC
    gpio_config_t reset_conf = {
        .pin_bit_mask = (1ULL << SHT30_RESET_GPIO),
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    gpio_config(&reset_conf);
    gpio_set_level(SHT30_RESET_GPIO, 0);   // 先拉低 Reset
#endif

    // 配置 Alert 引脚 (如果定义了有效的 GPIO)
#if SHT30_ALERT_GPIO != GPIO_NUM_NC
    gpio_config_t alert_conf = {
        .pin_bit_mask = (1ULL << SHT30_ALERT_GPIO),
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    gpio_config(&alert_conf);
#endif

    // 注意: I2C 初始化应在调用本函数之前完成
    // 例如: i2c_master_init();

    SHT3X_SetI2cAdr(i2cAddress);

    // 释放 Reset 引脚
#if SHT30_RESET_GPIO != GPIO_NUM_NC
    gpio_set_level(SHT30_RESET_GPIO, 1);
#endif

    ESP_LOGI(TAG, "SHT30 初始化完成, I2C 地址: 0x%02X", i2cAddress);
}

//-----------------------------------------------------------------------------
void SHT3X_SetI2cAdr(u8t i2cAddress)
{
    _i2cAddress = i2cAddress;
}

//-----------------------------------------------------------------------------
etError SHT3x_ReadSerialNumber(u32t* serialNumber)
{
    etError error;
    u16t serialNumWords[2];

    // 发送"读序列号"命令
    error = SHT3X_WriteCommand(CMD_READ_SERIALNBR);
    // 接收第一组数据 (2字节 + CRC)
    if (error == NO_ERROR) error = SHT3X_Read2BytesAndCrc(&serialNumWords[0], ACK, 100);
    // 接收第二组数据 (2字节 + CRC)
    if (error == NO_ERROR) error = SHT3X_Read2BytesAndCrc(&serialNumWords[1], NACK, 0);

    if (error == NO_ERROR)
    {
        *serialNumber = ((u32t)serialNumWords[0] << 16) | serialNumWords[1];
    }
    return error;
}

//-----------------------------------------------------------------------------
etError SHT3X_ReadStatus(u16t* status)
{
    etError error;

    // 发送"读状态寄存器"命令
    error = SHT3X_WriteCommand(CMD_READ_STATUS);
    // 读取状态寄存器 (2字节 + CRC)
    if (error == NO_ERROR) error = SHT3X_Read2BytesAndCrc(status, NACK, 0);

    return error;
}

//-----------------------------------------------------------------------------
etError SHT3X_ClearAllAlertFlags(void)
{
    // 发送"清除状态寄存器"命令
    return SHT3X_WriteCommand(CMD_CLEAR_STATUS);
}

//-----------------------------------------------------------------------------
etError SHT3X_GetTempAndHumi(ft* temperature, ft* humidity,
                              etRepeatability repeatability, etMode mode,
                              u8t timeout)
{
    etError error;

    switch (mode)
    {
        case MODE_CLKSTRETCH:
            error = SHT3X_GetTempAndHumiClkStretch(temperature, humidity,
                                                    repeatability, timeout);
            break;
        case MODE_POLLING:
            error = SHT3X_GetTempAndHumiPolling(temperature, humidity,
                                                 repeatability, timeout);
            break;
        default:
            error = PARM_ERROR;
            break;
    }
    return error;
}

//-----------------------------------------------------------------------------
etError SHT3X_GetTempAndHumiClkStretch(ft* temperature, ft* humidity,
                                        etRepeatability repeatability,
                                        u8t timeout)
{
    etError error;
    u16t    rawValueTemp = 0;
    u16t    rawValueHumi = 0;

    // 根据重复性选择对应的时钟拉伸测量命令
    switch (repeatability)
    {
        case REPEATAB_LOW:
            error = SHT3X_WriteCommand(CMD_MEAS_CLOCKSTR_L);
            break;
        case REPEATAB_MEDIUM:
            error = SHT3X_WriteCommand(CMD_MEAS_CLOCKSTR_M);
            break;
        case REPEATAB_HIGH:
            error = SHT3X_WriteCommand(CMD_MEAS_CLOCKSTR_H);
            break;
        default:
            error = PARM_ERROR;
            break;
    }

    // 等待至少 1ms 让传感器启动测量 (时钟拉伸模式需要)
    if (error == NO_ERROR) vTaskDelay(pdMS_TO_TICKS(1));

    // 读取温度原始值 (2字节 + CRC, ACK 表示后面还有数据)
    if (error == NO_ERROR) error = SHT3X_Read2BytesAndCrc(&rawValueTemp, ACK, timeout);
    // 读取湿度原始值 (2字节 + CRC, NACK 表示最后一条)
    if (error == NO_ERROR) error = SHT3X_Read2BytesAndCrc(&rawValueHumi, NACK, 0);

    if (error == NO_ERROR)
    {
        *temperature = SHT3X_CalcTemperature(rawValueTemp);
        *humidity    = SHT3X_CalcHumidity(rawValueHumi);
    }
    return error;
}

//-----------------------------------------------------------------------------
etError SHT3X_GetTempAndHumiPolling(ft* temperature, ft* humidity,
                                     etRepeatability repeatability,
                                     u8t timeout)
{
    etError error;

    // 根据重复性选择对应的轮询测量命令
    switch (repeatability)
    {
        case REPEATAB_LOW:
            error = SHT3X_WriteCommand(CMD_MEAS_POLLING_L);
            break;
        case REPEATAB_MEDIUM:
            error = SHT3X_WriteCommand(CMD_MEAS_POLLING_M);
            break;
        case REPEATAB_HIGH:
            error = SHT3X_WriteCommand(CMD_MEAS_POLLING_H);
            break;
        default:
            error = PARM_ERROR;
            break;
    }

    // 轮询等待 + 一次性读取 6 字节 (T_MSB, T_LSB, T_CRC, H_MSB, H_LSB, H_CRC)
    if (error == NO_ERROR)
    {
        int32_t retries = (timeout > 0) ? (int32_t)timeout : 255;
        uint8_t buf[6];
        bool ready = false;

        while (retries > 0)
        {
            // 尝试一次性读取全部 6 字节
            // 传感器未就绪时会 NACK 地址 → 返回超时错误
            if (i2c_recv_bytes(_i2cAddress, buf, 6, 5))
            {
                ready = true;
                break;
            }
            retries--;
            vTaskDelay(pdMS_TO_TICKS(1));
        }

        if (!ready)
        {
            error = TIMEOUT_ERROR;
        }

        if (error == NO_ERROR)
        {
            // 校验温度 CRC (buf[2] 是 buf[0..1] 的 CRC)
            error = SHT3X_CheckCrc(buf, 2, buf[2]);
            if (error == NO_ERROR)
            {
                u16t rawT = ((u16t)buf[0] << 8) | buf[1];
                *temperature = SHT3X_CalcTemperature(rawT);

                // 校验湿度 CRC (buf[5] 是 buf[3..4] 的 CRC)
                error = SHT3X_CheckCrc(buf + 3, 2, buf[5]);
                if (error == NO_ERROR)
                {
                    u16t rawH = ((u16t)buf[3] << 8) | buf[4];
                    *humidity = SHT3X_CalcHumidity(rawH);
                }
            }
        }
    }
    return error;
}

//-----------------------------------------------------------------------------
etError SHT3X_StartPeriodicMeasurment(etRepeatability repeatability,
                                       etFrequency frequency)
{
    etError error;

    // 根据重复性和频率选择对应的周期测量命令
    switch (repeatability)
    {
        case REPEATAB_LOW:
            switch (frequency)
            {
                case FREQUENCY_HZ5:  error = SHT3X_WriteCommand(CMD_MEAS_PERI_05_L);  break;
                case FREQUENCY_1HZ:  error = SHT3X_WriteCommand(CMD_MEAS_PERI_1_L);   break;
                case FREQUENCY_2HZ:  error = SHT3X_WriteCommand(CMD_MEAS_PERI_2_L);   break;
                case FREQUENCY_4HZ:  error = SHT3X_WriteCommand(CMD_MEAS_PERI_4_L);   break;
                case FREQUENCY_10HZ: error = SHT3X_WriteCommand(CMD_MEAS_PERI_10_L);  break;
                default:             error = PARM_ERROR;                               break;
            }
            break;

        case REPEATAB_MEDIUM:
            switch (frequency)
            {
                case FREQUENCY_HZ5:  error = SHT3X_WriteCommand(CMD_MEAS_PERI_05_M);  break;
                case FREQUENCY_1HZ:  error = SHT3X_WriteCommand(CMD_MEAS_PERI_1_M);   break;
                case FREQUENCY_2HZ:  error = SHT3X_WriteCommand(CMD_MEAS_PERI_2_M);   break;
                case FREQUENCY_4HZ:  error = SHT3X_WriteCommand(CMD_MEAS_PERI_4_M);   break;
                case FREQUENCY_10HZ: error = SHT3X_WriteCommand(CMD_MEAS_PERI_10_M);  break;
                default:             error = PARM_ERROR;                               break;
            }
            break;

        case REPEATAB_HIGH:
            switch (frequency)
            {
                case FREQUENCY_HZ5:  error = SHT3X_WriteCommand(CMD_MEAS_PERI_05_H);  break;
                case FREQUENCY_1HZ:  error = SHT3X_WriteCommand(CMD_MEAS_PERI_1_H);   break;
                case FREQUENCY_2HZ:  error = SHT3X_WriteCommand(CMD_MEAS_PERI_2_H);   break;
                case FREQUENCY_4HZ:  error = SHT3X_WriteCommand(CMD_MEAS_PERI_4_H);   break;
                case FREQUENCY_10HZ: error = SHT3X_WriteCommand(CMD_MEAS_PERI_10_H);  break;
                default:             error = PARM_ERROR;                               break;
            }
            break;

        default:
            error = PARM_ERROR;
            break;
    }
    return error;
}

//-----------------------------------------------------------------------------
etError SHT3X_ReadMeasurementBuffer(ft* temperature, ft* humidity)
{
    etError error;
    u16t    rawValueTemp = 0;
    u16t    rawValueHumi = 0;

    // 发送"读取测量数据"命令
    error = SHT3X_WriteCommand(CMD_FETCH_DATA);
    // 读取温度原始值
    if (error == NO_ERROR) error = SHT3X_Read2BytesAndCrc(&rawValueTemp, ACK, 0);
    // 读取湿度原始值
    if (error == NO_ERROR) error = SHT3X_Read2BytesAndCrc(&rawValueHumi, NACK, 0);

    if (error == NO_ERROR)
    {
        *temperature = SHT3X_CalcTemperature(rawValueTemp);
        *humidity    = SHT3X_CalcHumidity(rawValueHumi);
    }
    return error;
}

//-----------------------------------------------------------------------------
etError SHT3X_EnableHeater(void)
{
    return SHT3X_WriteCommand(CMD_HEATER_ENABLE);
}

//-----------------------------------------------------------------------------
etError SHT3X_DisableHeater(void)
{
    return SHT3X_WriteCommand(CMD_HEATER_DISABLE);
}

//-----------------------------------------------------------------------------
etError SHT3X_SetAlertLimits(ft humidityHighSet,   ft temperatureHighSet,
                              ft humidityHighClear, ft temperatureHighClear,
                              ft humidityLowClear,  ft temperatureLowClear,
                              ft humidityLowSet,    ft temperatureLowSet)
{
    etError error;

    // 写入告警限值 - 高置位
    error = SHT3X_WriteCommand(CMD_W_AL_LIM_HS);
    if (error == NO_ERROR) error = SHT3X_WriteAlertLimitData(humidityHighSet,
                                                              temperatureHighSet);

    if (error == NO_ERROR)
    {
        // 写入告警限值 - 高清除
        error = SHT3X_WriteCommand(CMD_W_AL_LIM_HC);
        if (error == NO_ERROR) error = SHT3X_WriteAlertLimitData(humidityHighClear,
                                                                  temperatureHighClear);
    }

    if (error == NO_ERROR)
    {
        // 写入告警限值 - 低清除
        error = SHT3X_WriteCommand(CMD_W_AL_LIM_LC);
        if (error == NO_ERROR) error = SHT3X_WriteAlertLimitData(humidityLowClear,
                                                                  temperatureLowClear);
    }

    if (error == NO_ERROR)
    {
        // 写入告警限值 - 低置位
        error = SHT3X_WriteCommand(CMD_W_AL_LIM_LS);
        if (error == NO_ERROR) error = SHT3X_WriteAlertLimitData(humidityLowSet,
                                                                  temperatureLowSet);
    }
    return error;
}

//-----------------------------------------------------------------------------
etError SHT3X_GetAlertLimits(ft* humidityHighSet,   ft* temperatureHighSet,
                              ft* humidityHighClear, ft* temperatureHighClear,
                              ft* humidityLowClear,  ft* temperatureLowClear,
                              ft* humidityLowSet,    ft* temperatureLowSet)
{
    etError error;

    // 读取告警限值 - 高置位
    error = SHT3X_WriteCommand(CMD_R_AL_LIM_HS);
    if (error == NO_ERROR) error = SHT3X_ReadAlertLimitData(humidityHighSet,
                                                             temperatureHighSet);

    if (error == NO_ERROR)
    {
        // 读取告警限值 - 高清除
        error = SHT3X_WriteCommand(CMD_R_AL_LIM_HC);
        if (error == NO_ERROR) error = SHT3X_ReadAlertLimitData(humidityHighClear,
                                                                 temperatureHighClear);
    }

    if (error == NO_ERROR)
    {
        // 读取告警限值 - 低清除
        error = SHT3X_WriteCommand(CMD_R_AL_LIM_LC);
        if (error == NO_ERROR) error = SHT3X_ReadAlertLimitData(humidityLowClear,
                                                                 temperatureLowClear);
    }

    if (error == NO_ERROR)
    {
        // 读取告警限值 - 低置位
        error = SHT3X_WriteCommand(CMD_R_AL_LIM_LS);
        if (error == NO_ERROR) error = SHT3X_ReadAlertLimitData(humidityLowSet,
                                                                 temperatureLowSet);
    }
    return error;
}

//-----------------------------------------------------------------------------
bt SHT3X_ReadAlert(void)
{
#if SHT30_ALERT_GPIO != GPIO_NUM_NC
    return (gpio_get_level(SHT30_ALERT_GPIO) != 0) ? TRUE : FALSE;
#else
    ESP_LOGW(TAG, "Alert 引脚未配置 (SHT30_ALERT_GPIO = GPIO_NUM_NC)");
    return FALSE;
#endif
}

//-----------------------------------------------------------------------------
etError SHT3X_SoftReset(void)
{
    etError error;

    error = SHT3X_WriteCommand(CMD_SOFT_RESET);

    // 等待 50ms 让传感器复位完成 (替代原来的 DelayMicroSeconds(50000))
    if (error == NO_ERROR) vTaskDelay(pdMS_TO_TICKS(50));

    return error;
}

//-----------------------------------------------------------------------------
void SHT3X_HardReset(void)
{
#if SHT30_RESET_GPIO != GPIO_NUM_NC
    // 拉低 Reset 引脚
    gpio_set_level(SHT30_RESET_GPIO, 0);

    // 等待 100ms (替代原来的 DelayMicroSeconds(100000))
    vTaskDelay(pdMS_TO_TICKS(100));

    // 释放 Reset 引脚
    gpio_set_level(SHT30_RESET_GPIO, 1);

    // 等待 50ms 让传感器完成复位 (替代原来的 DelayMicroSeconds(50000))
    vTaskDelay(pdMS_TO_TICKS(50));

    ESP_LOGI(TAG, "SHT30 硬件复位完成");
#else
    ESP_LOGW(TAG, "Reset 引脚未配置 (SHT30_RESET_GPIO = GPIO_NUM_NC), 跳过硬件复位");
#endif
}

//-----------------------------------------------------------------------------
static u8t SHT3X_CalcCrc(u8t data[], u8t nbrOfBytes)
{
    u8t bit;
    u8t crc = 0xFF;
    u8t byteCtr;

    // 用给定多项式计算 8-bit 校验和
    for (byteCtr = 0; byteCtr < nbrOfBytes; byteCtr++)
    {
        crc ^= (data[byteCtr]);
        for (bit = 8; bit > 0; --bit)
        {
            if (crc & 0x80) crc = (crc << 1) ^ POLYNOMIAL;
            else            crc = (crc << 1);
        }
    }
    return crc;
}

//-----------------------------------------------------------------------------
static etError SHT3X_CheckCrc(u8t data[], u8t nbrOfBytes, u8t checksum)
{
    u8t crc;
    crc = SHT3X_CalcCrc(data, nbrOfBytes);
    if (crc != checksum) return CHECKSUM_ERROR;
    else                 return NO_ERROR;
}

//-----------------------------------------------------------------------------
static ft SHT3X_CalcTemperature(u16t rawValue)
{
    // T = -45 + 175 * rawValue / (2^16-1)
    return 175.0f * (ft)rawValue / 65535.0f - 45.0f;
}

//-----------------------------------------------------------------------------
static ft SHT3X_CalcHumidity(u16t rawValue)
{
    // RH = rawValue / (2^16-1) * 100
    return 100.0f * (ft)rawValue / 65535.0f;
}

//-----------------------------------------------------------------------------
static u16t SHT3X_CalcRawTemperature(ft temperature)
{
    // rawT = (temperature + 45) / 175 * (2^16-1)
    return (u16t)((temperature + 45.0f) / 175.0f * 65535.0f);
}

//-----------------------------------------------------------------------------
static u16t SHT3X_CalcRawHumidity(ft humidity)
{
    // rawRH = humidity / 100 * (2^16-1)
    return (u16t)(humidity / 100.0f * 65535.0f);
}
