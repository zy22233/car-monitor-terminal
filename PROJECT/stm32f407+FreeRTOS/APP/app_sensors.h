#ifndef __APP_SENSORS_H
#define __APP_SENSORS_H

#include "stm32f4xx.h"

/* 创建传感器任务：MPU6050（20ms）+ 电位器 ADC（100ms）-> OLED 快照 */
void app_sensors_start(void);

/* 1 = MPU6050 在总线上有应答 */
uint8_t app_sensors_mpu_ok(void);

#endif
