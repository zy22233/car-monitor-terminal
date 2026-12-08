#ifndef __RS485_H
#define __RS485_H

#include <stdint.h>

/* RS485 链路 = USART2（PA2 TX / PA3 RX）+ 板载 SP3485 收发器
 *
 * 方向控制脚 RS485_RE = PG8：收发器的 RE 和 DE 连在一起，
 *   PG8 = 0  接收（默认。空闲时必须停在接收，否则会漏掉主板发来的请求）
 *   PG8 = 1  发送
 * 发送函数等到最后一个字节真正移出线路（TC 标志）之后才把 PG8 拉低；
 * 只等到 TXE 就切方向，最后一个字节会被截掉一半。
 *
 * 接收侧和 usart3.c 一样用中断 + 环形缓冲：一帧请求在几毫秒内到完，
 * 只靠任务轮询会把字节漏光。
 * 读函数靠 vTaskDelay 阻塞，所以只能从任务里调用，不能在中断里用。
 *
 * 板上的 UART2 跳线帽必须插在靠 RS485 的一侧，否则 USART2 被接到了
 * 排针 P5 上，收发器收不到任何波形。
 */

void     rs485_init(uint32_t baud);

/* 丢掉接收缓冲里的残留字节（噪声、半截帧） */
void     rs485_flush(void);

/* 取出一个原始字节，超时返回 -1 */
int16_t  rs485_getc(uint16_t timeout_ms);

/* 环形缓冲里当前待处理的字节数（诊断用） */
uint16_t rs485_rx_pending(void);

/* 线路错误计数（诊断用）：ore = 溢出，fe = 帧格式 / 噪声错误。
   两个指针都可以传 0 表示不取。 */
void     rs485_err_counts(uint16_t *ore, uint16_t *fe);

/* 发送一帧并等它发完，然后切回接收。
   调用期间占用当前任务：19200 波特下每个字节约 0.52 ms。 */
void     rs485_send(const uint8_t *buf, uint16_t len);

/* 收一帧：等到第一个字节（最多 timeout_ms），之后只要线上空闲超过
   gap_ms 就认为这一帧结束了。
   返回收到的字节数；0 = 超时，一个字节都没来。
   帧长超过 max 时只保留前 max 个字节，剩下的照常丢弃到帧结束。       */
uint16_t rs485_read_frame(uint8_t *buf, uint16_t max,
                          uint16_t timeout_ms, uint16_t gap_ms);

#endif
