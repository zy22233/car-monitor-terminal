#ifndef __USART1_H
#define __USART1_H

#include "stm32f4xx.h"

/* USART1：PA9 = TX，PA10 = RX，115200 8N1，中断 + 环形缓冲接收
 *
 * 板上 USART1 带一颗 CH340G USB 转串口芯片，把板子自带的 USB 线插上，
 * PC 上就会出现一个普通的 COM 口（调试串口）。
 *
 * 副板只用它做调试：
 *   打印  开机信息、屏的 ID、收发的每一帧 Modbus（RS485_DEBUG_ECHO）
 *   命令  '$' 开头的文本命令，由 APP 注册的处理器执行，目前只有 "$RS"
 */

void usart1_init(void);

/* 以 '$' 开头的文本命令。BSP 不应该包含 APP 的头文件，
   所以由 app_rs485.c 在启动时注册处理函数。              */
typedef void (*usart1_cmd_hook_t)(const char *line, uint8_t len);

void    usart1_set_cmd_hook(usart1_cmd_hook_t hook);

/* 原始字节输出，在 TXE 上阻塞并带有上限保护；由内部互斥锁串行化，
   多个任务同时打印不会交错                                              */
void    usart1_write(const char *s, uint16_t len);
void    usart1_puts(const char *s);

/* 消费已经缓存的主机命令，每条以 '\r' 或 '\n' 结束。由一个周期性任务调用；
   字节本身用中断到达，所以无论轮询多慢都不会丢数据。                    */
uint8_t usart1_poll(void);

#endif
