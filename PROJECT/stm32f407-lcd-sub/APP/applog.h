#ifndef __APPLOG_H
#define __APPLOG_H

#include <stdint.h>

/* 最小错误日志：保存在 RAM 里的 8 条环形缓冲。
 * 一条日志 = "错误码 + 短 ASCII 标签"：
 *   错误码可以在 OLED / 串口 / 调试器里看到，标签说明是哪个模块。
 * 错误码格式：0xMMEE，高字节是模块，低字节是事件。
 */

#define APPLOG_OK           0x0000u
#define APPLOG_E_CLOUD      0x0701u   /* cloud：模块/网络故障 */

#define APPLOG_E_SENSOR     0x0101u   /* DHT11 读取失败 */
#define APPLOG_E_IMU        0x0102u   /* MPU6050 初始化/读取失败 */
#define APPLOG_E_CAN        0x0201u   /* CAN 总线错误/离线 */
#define APPLOG_E_I2C        0x0301u   /* I2C 总线恢复 */
#define APPLOG_E_WDT_STARVE 0x0401u   /* 看门狗：任务饿死 */
#define APPLOG_E_STACK_OVF  0x0501u   /* 任务栈溢出 */
#define APPLOG_E_MALLOC     0x0601u   /* 堆分配失败 */
#define APPLOG_E_MODBUS_CRC 0x0801u   /* RS485：发给本机但校验不过的帧 */
#define APPLOG_E_LCD_ID     0x0901u   /* LCD：读到的驱动 ID 不是 0x9341 */

void        applog(uint16_t code, const char *tag);
uint16_t    applog_last_code(void);
const char *applog_last_tag(void);
uint16_t    applog_total(void);          /* 累计错误条数 */

/** 读取 age 指定的日志；0 = 最新一条，超出范围返回 NULL */
const void *applog_get(uint8_t age);

#endif
