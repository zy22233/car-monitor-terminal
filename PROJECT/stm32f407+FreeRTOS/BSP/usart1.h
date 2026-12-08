#ifndef __USART1_H
#define __USART1_H

#include "stm32f4xx.h"

/* USART1：PA9 = TX，PA10 = RX，115200 8N1，中断 + 环形缓冲接收。
 *
 * 蓝板在 USART1 上带了一颗 CH340G USB 转串口芯片，所以把板子自带的
 * USB 线插上，PC 上就会出现一个普通的 COM 口。
 *
 * 两个方向，自 2026-12-02 起都可用：
 *   TX  can1_send() 会把每一帧发送内容以 SLCAN 文本行的形式镜像到这里
 *       （"T<id><dlc><data>\r"），方便 PC 观察总线。
 *   RX  主机命令在行处理函数里解码：每条命令都会收到 "\r" 成功应答，
 *       "T..." 还会作为真正的 CAN 帧发出去，并喂给 rx hook，于是板子
 *       能对 PC 通过自己的 USB 线发来的请求做出响应。
 *
 * 仅用于调试——真正的流量仍然从 PD0/PD1 上的 CAN1 以 250 kbit/s 发出；
 * 这条串口链路从不取代总线。
 */
void usart1_init(void);

/* 主机命令解码器对每条完整的 "T..." 行调用它：
   BSP 不应包含 APP 的头文件，所以由 app_can.c 注册 j1939_on_rx */
typedef void (*usart1_rx_hook_t)(uint32_t id, const uint8_t *data, uint8_t len);

void    usart1_set_rx_hook(usart1_rx_hook_t hook);

/* 以 '$' 开头的文本命令（如黑匣子 $BB）。BSP 不直接依赖 APP，
   由 app_blackbox.c 在启动时注册处理函数。                   */
typedef void (*usart1_cmd_hook_t)(const char *line, uint8_t len);

void    usart1_set_cmd_hook(usart1_cmd_hook_t hook);

/* 追加第二个命令处理函数（第一个给 $BB，第二个给 $RS）。
   两个处理函数都会收到每条 '$' 命令，各自判断前缀。               */
void    usart1_add_cmd_hook(usart1_cmd_hook_t hook);

/* 原始字节输出，在 TXE 上阻塞并带有上限保护；由内部锁串行化，
   保证镜像行和应答行不会交错                                       */
void    usart1_write(const char *s, uint16_t len);
void    usart1_puts(const char *s);

/* 把一帧 CAN 镜像为 "T IIIIIIII D XX..XX \r" */
void    usart1_mirror_can(uint32_t id, const uint8_t *data, uint8_t len);

/* 消费已缓存的主机命令，每条都以 '\r'（SLCAN 成功）应答，并
   分派 "T..." 行。由一个周期性任务调用；字节本身由中断到达，
   所以无论轮询多稀疏都不会丢数据。                                  */
uint8_t usart1_poll(void);

#endif
