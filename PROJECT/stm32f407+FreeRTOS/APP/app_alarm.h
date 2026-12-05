#ifndef _APP_ALARM_H
#define _APP_ALARM_H

#include <stdint.h>

/* ============================================================
 * 告警模块（纯逻辑，不碰 GPIO）
 *
 * 输入是 app_sensors 每 20 ms 送来的一帧数据：
 *   1. app_sensors 每 20 ms 调用一次
 *   2. 用这一帧调用 app_alarm_update() 判断
 *   3. 输出等级 + 文字 + 位图，供三处使用：
 *        - OLED 告警页：显示 app_alarm_text()
 *        - LED 指示：按 app_alarm_active() 切换闪烁
 *        - J1939 65280：app_alarm_level() 发给上位机
 *
 * 注意：本模块不包含任何硬件操作，可以在 PC 上单独编译
 *       测试（tests/test_alarm.c）。
 * ============================================================ */

/* 告警等级：与 J1939 65280 B7 的低两位一致 */
#define ALARM_NONE      0u   /* 正常 */
#define ALARM_NOTICE    1u   /* 注意：提示一级 */
#define ALARM_WARN      2u   /* 警告：需要处理 */

/* 告警位图：每一位记录一种触发的规则 */
#define ALARM_BIT_SPEED     0x0001u
#define ALARM_BIT_COOLANT   0x0002u
#define ALARM_BIT_ROLL      0x0004u
#define ALARM_BIT_IMU       0x0008u
#define ALARM_BIT_ENV       0x0010u

/* ---------------- 阈值与回差 ----------------
 * 每个规则都有两个阈值：*_NOTICE 是"开始报"，*_CLEAR 是"恢复"；
 * 两者之间的差值就是回差，防止数值抖动导致告警反复。
 * 改阈值只需要改下面的数字，逻辑在 app_alarm.c。
 */
#define ALARM_SPEED_NOTICE_KMH   90
#define ALARM_SPEED_WARN_KMH    110
#define ALARM_SPEED_CLEAR_KMH    85

#define ALARM_COOLANT_NOTICE_C   95   /* 冷却液温度 = 环境温度 + 40 */
#define ALARM_COOLANT_CLEAR_C    90

#define ALARM_ROLL_NOTICE_D10   300   /* 30.0 度 */
#define ALARM_ROLL_CLEAR_D10    250   /* 25.0 度 */

/* 判断一次需要的输入，由 app_sensors 填好 */
typedef struct
{
    int16_t speed_kmh;    /* 模拟车速，来自 PA5 电位器 */
    int16_t coolant_c;    /* 冷却液温度 = 环境温度 + 40 */
    int16_t roll_d10;     /* 侧倾角，单位 0.1 度 */
    uint8_t mpu_ok;       /* 1 = IMU 正常 */
    uint8_t env_ok;       /* 1 = 温湿度正常 */
} app_alarm_input_t;

void        app_alarm_init(void);
void        app_alarm_update(const app_alarm_input_t *in);

uint8_t     app_alarm_level(void);    /* 0 / 1 / 2 */
const char *app_alarm_text(void);     /* UTF-8 文字，直接给 OLED */
uint16_t    app_alarm_bits(void);     /* 当前触发了哪些告警 */
uint8_t     app_alarm_active(void);   /* 1 = 当前至少有一个告警 */

/* ---- 运行期阈值（G8 云端下行） ---------------------------------
 * 由云端任务生成，由传感器任务使用。传 <= 0 的值表示保持当前设置，
 * 超出范围的值会被钳位。
 *   speed：notice = 1 级阈值，warn = 2 级阈值
 *   coolant：单位摄氏度，roll：单位度（函数内部会换算成 0.1 度）
 */
void    app_alarm_set_speed(int16_t notice_kmh, int16_t warn_kmh);
void    app_alarm_set_coolant(int16_t notice_c);
void    app_alarm_set_roll(int16_t notice_deg);

int16_t app_alarm_speed_notice(void);
int16_t app_alarm_speed_warn(void);
int16_t app_alarm_coolant_notice(void);
int16_t app_alarm_roll_notice(void);

#endif
