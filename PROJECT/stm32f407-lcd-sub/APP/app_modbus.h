#ifndef __APP_MODBUS_H
#define __APP_MODBUS_H

#include <stdint.h>
#include "mb_regs.h"

/* ==========================================================================
 * Modbus RTU 从站（纯逻辑，不碰串口和 GPIO）
 *
 * 输入一帧请求字节，输出应答帧字节。串口收发、方向切换都在
 * BSP/rs485.c，任务编排在 APP/app_rs485.c。
 * 不依赖任何硬件，所以能在电脑上单独编译测试（tests/test_modbus.c）。
 *
 * 帧格式（多字节量都是高字节在前，和 J1939 的小端相反）：
 *   读：      [地址][0x03][起始地址 2 字节][数量 2 字节][CRC 2 字节]
 *   读应答：  [地址][0x03][字节数][数据 ...][CRC]
 *   写单个：  [地址][0x06][地址 2 字节][数值 2 字节][CRC]        应答 = 原样回显
 *   写多个：  [地址][0x10][起始地址 2][数量 2][字节数][数据 ...][CRC]
 *   写应答：  [地址][0x10][起始地址 2][数量 2][CRC]
 *   异常应答：[地址][功能码 | 0x80][异常码][CRC]
 * CRC16：多项式 0xA001，初值 0xFFFF，线上低字节在前。
 * ========================================================================== */

#define MODBUS_FC_READ       0x03u
#define MODBUS_FC_WRITE_ONE  0x06u
#define MODBUS_FC_WRITE_MANY 0x10u

#define MODBUS_EXC_FUNC      0x01u   /* 不支持的功能码           */
#define MODBUS_EXC_ADDR      0x02u   /* 寄存器地址越界           */
#define MODBUS_EXC_VALUE     0x03u   /* 数量或字节数不对         */

#define MODBUS_QTY_MAX       32u     /* 一次读 / 写最多的寄存器数（协议上限之内） */

#define MODBUS_REQ_MAX       32u     /* 请求帧上限：写 10 个寄存器 = 9 + 20 + 2 = 31 字节 */
#define MODBUS_RESP_MAX      72u     /* 应答帧上限：读 32 个寄存器 = 5 + 64 = 69 字节     */

uint16_t modbus_crc16(const uint8_t *buf, uint16_t len);

/* 把 CRC 追加到 buf 的第 len 个字节之后（buf 至少要有 len + 2 字节） */
void     modbus_append_crc(uint8_t *buf, uint16_t len);

/* 处理一帧请求。regs / reg_num 是从站的寄存器表。
 * 返回值 > 0 = 应答帧长度，已放进 resp，可以直接发送
 *        0   = 不应答：帧不完整、CRC 不对，或地址不是本机
 * 请求合法但无法执行（功能码不支持、地址越界 ...）时返回异常应答，
 * 同样是 > 0。                                                            */
uint16_t modbus_slave_handle(const uint8_t *req, uint16_t req_len,
                             uint16_t *regs, uint16_t reg_num,
                             uint8_t *resp, uint16_t resp_size);

/* ==========================================================================
 * 主站侧（主板用）：组请求帧、校验应答、取出读到的寄存器
 * 和从站部分一样不碰硬件，PC 上可测。
 * ========================================================================== */

#define MODBUS_RESP_OK        0u   /* 应答正确                       */
#define MODBUS_RESP_EXCEPTION 1u   /* 从站回了异常应答，*exc 是异常码 */
#define MODBUS_RESP_BAD       2u   /* 帧不完整 / CRC 错 / 对不上      */

/* 组 0x03 读请求，成功返回帧长（8），参数非法或缓冲区不够返回 0 */
uint16_t modbus_build_read(uint8_t addr, uint16_t start, uint16_t qty,
                           uint8_t *out, uint16_t out_size);

/* 组 0x10 写多个请求，成功返回帧长，失败返回 0 */
uint16_t modbus_build_write_many(uint8_t addr, uint16_t start, uint16_t qty,
                                 const uint16_t *data,
                                 uint8_t *out, uint16_t out_size);

/* 校验一帧应答是否对应 req。exc 可为 0；返回 MODBUS_RESP_xxx */
uint8_t modbus_check_response(const uint8_t *req, uint16_t req_len,
                              const uint8_t *resp, uint16_t resp_len,
                              uint8_t *exc);

/* 把 0x03 应答里的数据取成寄存器数组，返回取到的个数。
   调用前应先通过 modbus_check_response()。                           */
uint16_t modbus_parse_read(const uint8_t *resp, uint16_t resp_len,
                           uint16_t *regs, uint16_t max);

#endif
