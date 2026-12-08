#ifndef __MB_REGS_H
#define __MB_REGS_H

/* ==========================================================================
 * RS485 / Modbus RTU 寄存器表 —— 主板和副板共用的唯一依据
 *
 * 和 docs/J1939-PGN契约.md 的地位相同：任何一端要改地址、含义或单位，
 * 必须先改这个文件，再改两端代码，最后联调。
 *
 * 链路：两块板都用板载 SP3485 收发器，USART2（PA2/PA3），19200 8N1。
 * 角色：主板是主站（只有它会发起请求），副板是从站，地址 1，只回答。
 * 节拍：主板每 200 ms 先用功能码 0x10 把整车数据整块写进来，
 *       再用功能码 0x03 读副板信息（0x0010 起）。
 *
 * 寄存器 = 从站内存里按地址编号的 16 位数据格。
 * 所有寄存器都属于"保持寄存器"（功能码 0x03 读 / 0x06、0x10 写）。
 * ========================================================================== */

#include <stdint.h>

#define MB_SLAVE_ADDR       1u        /* 副站的 Modbus 地址 */
#define MB_BAUD             19200u    /* 8N1 */

/* --------------------------------------------------------------------------
 * 0x0000 ~ 0x0009  整车数据：主板写、副板只读显示
 * 顺序和字段含义与主板 APP/j1939.h 的 j1939_input_t 一一对应，
 * 主板不需要做任何换算，逐字段填进去即可。
 * -------------------------------------------------------------------------- */
#define MB_REG_SPD          0x0000u   /* 车速，×256 km/h（同 PGN 65265 的 B1-B2） */
#define MB_REG_PEDAL        0x0001u   /* 踏板 %；0xFFFF = 不可用                   */
#define MB_REG_COOLANT      0x0002u   /* 冷却液温度 ℃，有符号                     */
#define MB_REG_AMBIENT      0x0003u   /* 环境温度 ℃，有符号                       */
#define MB_REG_HUMI         0x0004u   /* 湿度 %；0xFFFF = 不可用                   */
#define MB_REG_ROLL         0x0005u   /* 侧倾角，×0.1 °，有符号                    */
#define MB_REG_PITCH        0x0006u   /* 俯仰角，×0.1 °，有符号                    */
#define MB_REG_YAW          0x0007u   /* 横摆角速度，×0.1 °/s，有符号              */
#define MB_REG_ALARM        0x0008u   /* 低字节 = 告警等级，高字节 = 告警位图      */
#define MB_REG_STATUS       0x0009u   /* 状态位，同 PGN 65280 的 B7                */
#define MB_REG_DISPLAY_NUM  10u       /* 上面一共 10 个                            */

/* 数值有没有效看状态位，不用 0 冒充真值（与 J1939 契约同一规则） */
#define MB_STATUS_IMU       0x0001u   /* bit0 IMU（MPU6050）在线 → 姿态三个值有效  */
#define MB_STATUS_DHT11     0x0002u   /* bit1 温湿度传感器在线 → 温度湿度有效      */
#define MB_STATUS_CAN       0x0004u   /* bit2 CAN 总线在线                         */
#define MB_STATUS_VALID     0x0020u   /* bit5 数据有效（首次采集已完成）→ 车速踏板 */
#define MB_STATUS_MQTT      0x0040u   /* bit6 WiFi / MQTT 已连接                   */
#define MB_STATUS_ESP       0x0080u   /* bit7 ESP8266 已应答 AT                    */

/* 告警等级（低字节） */
#define MB_ALARM_NONE       0u        /* 正常 */
#define MB_ALARM_NOTICE     1u        /* 注意 */
#define MB_ALARM_WARN       2u        /* 警告 */

/* 告警位图（高字节），与主板 APP/app_alarm.h 的 ALARM_BIT_x 相同 */
#define MB_ALARM_SPEED      0x0001u   /* 超速       */
#define MB_ALARM_COOLANT    0x0002u   /* 水温过高   */
#define MB_ALARM_ROLL       0x0004u   /* 侧倾过大   */
#define MB_ALARM_IMU        0x0008u   /* IMU 故障   */
#define MB_ALARM_ENV        0x0010u   /* 温湿度故障 */

#define MB_ALARM_LEVEL(v)   ((uint8_t)((v) & 0xFFu))
#define MB_ALARM_BITS(v)    ((uint8_t)(((v) >> 8) & 0xFFu))

/* --------------------------------------------------------------------------
 * 0x0010 ~ 0x0013  副板信息：副板自己维护，主板可以读
 * -------------------------------------------------------------------------- */
#define MB_REG_FW_VER       0x0010u   /* 副板固件版本，高字节主版本低字节次版本 */
#define MB_REG_UPTIME       0x0011u   /* 副板运行时间，秒，16 位自由回绕       */
#define MB_REG_RX_OK        0x0012u   /* 收到并正确处理的帧数                  */
#define MB_REG_RX_ERR       0x0013u   /* 地址是本机、但校验不过的帧数          */

#define MB_FW_VERSION       0x0100u   /* v1.0 */

#define MB_REG_NUM          0x0014u   /* 寄存器总数：0x0000 ~ 0x0013            */

#endif
