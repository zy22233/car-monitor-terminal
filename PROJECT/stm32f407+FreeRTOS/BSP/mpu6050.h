#ifndef __MPU6050_H
#define __MPU6050_H

#include "stm32f4xx.h"

/* MPU6050 挂在共享 I2C 总线（PB8/PB9）上，AD0 = GND -> 0x68 */
#define MPU6050_ADDR        0xD0

typedef struct
{
    int16_t ax, ay, az;      /* 加速度原始值，16384 LSB/g  */
    int16_t gx, gy, gz;      /* 陀螺仪原始值，16.4 LSB/dps */
    int16_t temp;            /* 温度原始值                 */
} mpu6050_raw_t;

uint8_t mpu6050_init(void);                                  /* 0 = 正常 */
uint8_t mpu6050_read_raw(mpu6050_raw_t *raw);                /* 0 = 正常 */

/* 互补滤波，dt 单位 ms；角度单位 0.1 度 */
void mpu6050_update(uint16_t dt_ms, int16_t *roll_d10, int16_t *pitch_d10);
void mpu6050_reset_filter(void);

/* 最近一次的 Z 轴角速度，单位 0.1 度/秒 */
int16_t mpu6050_yaw_rate_d10(void);

#endif
