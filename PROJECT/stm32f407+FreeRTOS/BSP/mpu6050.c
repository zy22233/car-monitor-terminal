#include "mpu6050.h"
#include "iic.h"
#include "delay.h"
#include <math.h>

#define REG_SMPLRT_DIV    0x19  //采样率分频
#define REG_CONFIG        0x1A  //通用配置寄存器
#define REG_GYRO_CONFIG   0x1B  //陀螺仪配置寄存器
#define REG_ACCEL_CONFIG  0x1C  //加速度计配置寄存器
#define REG_ACCEL_XOUT_H  0x3B  //数据区起点
#define REG_PWR_MGMT_1    0x6B  //电源管理
#define REG_WHO_AM_I      0x75  //设备地址

static float s_roll  = 0.0f; //横滚角
static float s_pitch = 0.0f; //俯仰角
static int16_t s_yaw_d10 = 0; //航向角

uint8_t mpu6050_init(void)
{
    uint8_t id = 0;

    iic_init();

    iic_write_reg(MPU6050_ADDR, REG_PWR_MGMT_1, 0x80);   /* 复位 */
    delay_ms(100);
    iic_write_reg(MPU6050_ADDR, REG_PWR_MGMT_1, 0x01);   /* 时钟源 PLL，陀螺仪 X 轴参考 */
    delay_ms(10);

    if (iic_read_regs(MPU6050_ADDR, REG_WHO_AM_I, &id, 1) != 0) return 1;
    if (id != 0x68) return 2;

    iic_write_reg(MPU6050_ADDR, REG_SMPLRT_DIV,   0x09); /* 1kHz/(1+9) = 100Hz */
    iic_write_reg(MPU6050_ADDR, REG_CONFIG,       0x03); /* DLPF 44Hz */
    iic_write_reg(MPU6050_ADDR, REG_GYRO_CONFIG,  0x18); /* ±2000 dps */
    iic_write_reg(MPU6050_ADDR, REG_ACCEL_CONFIG, 0x00); /* ±2g */
    return 0;
}

uint8_t mpu6050_read_raw(mpu6050_raw_t *raw)
{
    uint8_t buf[14];

    if (raw == 0) return 1;
    if (iic_read_regs(MPU6050_ADDR, REG_ACCEL_XOUT_H, buf, 14) != 0) return 2;

    raw->ax   = (int16_t)((buf[0]  << 8) | buf[1]);
    raw->ay   = (int16_t)((buf[2]  << 8) | buf[3]);
    raw->az   = (int16_t)((buf[4]  << 8) | buf[5]);
    raw->temp = (int16_t)((buf[6]  << 8) | buf[7]);
    raw->gx   = (int16_t)((buf[8]  << 8) | buf[9]);
    raw->gy   = (int16_t)((buf[10] << 8) | buf[11]);
    raw->gz   = (int16_t)((buf[12] << 8) | buf[13]);
    return 0;
}

void mpu6050_reset_filter(void)
{
    s_roll    = 0.0f;
    s_pitch   = 0.0f;
    s_yaw_d10 = 0;
}

int16_t mpu6050_yaw_rate_d10(void)
{
    return s_yaw_d10;
}

/* 加速度角度 -> 陀螺仪积分 -> 互补滤波 */
void mpu6050_update(uint16_t dt_ms, int16_t *roll_d10, int16_t *pitch_d10)
{
    mpu6050_raw_t r;
    double ax, ay, az, acc_roll, acc_pitch;
    double gx_dps, gy_dps, dt;
    double k = 0.98;

    if (mpu6050_read_raw(&r) != 0) return;

    ax = (double)r.ax;
    ay = (double)r.ay;
    az = (double)r.az;

    acc_roll  = atan2(ay, az) * 57.29577951308232;
    acc_pitch = atan2(-ax, sqrt(ay * ay + az * az)) * 57.29577951308232;

    gx_dps = (double)r.gx / 16.4;
    gy_dps = (double)r.gy / 16.4;
    dt     = (double)dt_ms / 1000.0;

    s_roll  = (float)(k * (s_roll  + gx_dps * dt) + (1.0 - k) * acc_roll);
    s_pitch = (float)(k * (s_pitch + gy_dps * dt) + (1.0 - k) * acc_pitch);

    s_yaw_d10 = (int16_t)((double)r.gz / 16.4 * 10.0);

    if (roll_d10)  *roll_d10  = (int16_t)(s_roll  * 10.0f);
    if (pitch_d10) *pitch_d10 = (int16_t)(s_pitch * 10.0f);
}
