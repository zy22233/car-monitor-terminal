#ifndef __APP_RS485_H
#define __APP_RS485_H

#include <stdint.h>

/* RS485 从站任务：Modbus RTU，地址 1
 *
 * 主板（主站）每 200 ms 过来一次：先写 0x0000 起的整车数据，
 * 再读 0x0010 起的副板信息。本任务只做三件事：
 *   1. 收一帧、交给 app_modbus 处理、把应答发回去
 *   2. 每次主板写完，把整车数据快照交给界面（app_ui_set_data）
 *   3. 维护"主板在不在线"和收发统计，供界面和调试串口查看
 *
 * 串口收发在 BSP/rs485.c，帧格式在 APP/app_modbus.c，寄存器含义在 APP/mb_regs.h。 */

#define RS485_LINK_WAIT     0u   /* 上电后还没收到过主板的帧 */
#define RS485_LINK_ONLINE   1u   /* 最近 1 s 内收到过合法帧   */
#define RS485_LINK_OFFLINE  2u   /* 收到过，但已超过 1 s 没再收到 */

/* main() 里、调度器启动前调用：初始化调试串口、RS485，创建任务 */
void     app_rs485_start(void);

uint8_t  app_rs485_link(void);

/* 累计统计：正确处理的帧数 / 地址是本机但校验不过的帧数 */
void     app_rs485_stats(uint16_t *rx_ok, uint16_t *rx_err);

#endif
