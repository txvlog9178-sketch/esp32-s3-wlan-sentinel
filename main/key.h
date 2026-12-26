#ifndef __KEY_H
#define __KEY_H

#include <stdint.h>
#include <stdbool.h>

void Key_Init(void);
uint8_t Key_GetNum(void);

/**
 * @brief 查询指定按键被持续按下的时间
 * @param key  按键编号 (1/2/3)
 * @return 持续时间 (ms)，未按下返回 0
 */
uint32_t Key_GetHoldMs(uint8_t key);

/**
 * @brief 查询指定按键是否处于按下状态（去抖后的稳定按下）
 * @param key  按键编号 (1/2/3)
 * @return true=按下, false=未按下
 */
bool Key_IsPressed(uint8_t key);

void Key_Timer_Start(void);

#endif
