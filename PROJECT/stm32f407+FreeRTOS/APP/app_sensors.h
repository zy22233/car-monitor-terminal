#ifndef __APP_SENSORS_H
#define __APP_SENSORS_H

#include "stm32f4xx.h"

/* 创建传感器任务：MPU6050（20 ms）+ 车速 ADC（100 ms）+ 光照（20 ms）
   + DHT11，结果直接写 J1939 快照（主板已无本地显示）。 */
void app_sensors_start(void);

/* 1 = MPU6050 在总线上有应答 */
uint8_t app_sensors_mpu_ok(void);

#endif
