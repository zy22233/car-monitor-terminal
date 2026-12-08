#ifndef __APP_RS485_H
#define __APP_RS485_H

#include <stdint.h>
#include "mb_regs.h"

/* ==========================================================================
 * 主板侧 Modbus 主站（RS485）
 *
 * 每 200 ms 一个周期：
 *   1. 用 0x10 把整车快照整块写到副板 0x0000 ~ 0x0009
 *   2. 用 0x03 读回副板信息 0x0010 ~ 0x0013
 * 单次应答超时 50 ms；连续 3 个周期失败判离线，一旦成功自动恢复在线。
 * ========================================================================== */

#define RS485_LINK_WAIT     0u   /* 还没跟副板成功通过一次话 */
#define RS485_LINK_ONLINE   1u   /* 正常                     */
#define RS485_LINK_OFFLINE  2u   /* 连续失败，判离线         */

typedef struct
{
    uint8_t  link;        /* RS485_LINK_xxx                 */
    uint16_t ok;          /* 成功周期数（16 位回绕）        */
    uint16_t err;         /* 失败周期数                     */
    uint8_t  exc;         /* 最近一次异常码，0 = 无         */
    uint16_t sub_ver;     /* 副板固件版本                   */
    uint16_t sub_uptime;  /* 副板运行时间，秒               */
    uint16_t sub_rx_ok;   /* 副板收到的合法帧数             */
    uint16_t sub_rx_err;  /* 副板校验错帧数                 */
    uint16_t regs[MB_REG_DISPLAY_NUM];  /* 最近一次写给副板的快照 */
} rs485_status_t;

void    app_rs485_start(void);

uint8_t app_rs485_link(void);          /* RS485_LINK_xxx */
uint8_t app_rs485_ok(void);            /* 1 = 在线       */

/* 线程安全地把状态和最近快照拷出来（给界面、$RS、日志用） */
void    app_rs485_get_status(rs485_status_t *out);

/* 调试串口命令 "$RS"：链路状态 + 副板信息 + 最近快照 */
void    app_rs485_console(const char *line, uint8_t len);

#endif
