#ifndef __USART3_H
#define __USART3_H

#include <stdint.h>

/* USART3 = ESP8266 WiFi 模块链路（PB10 TX / PB11 RX，经 J10）
 *
 * 与 USART1 是同一个教训：一条 AT 应答可能一下子就来几十个字节，
 * 所以接收侧必须用中断 + 环形缓冲。只靠 10 ms 轮询的循环只能看到
 * 最后两个字节（DR 加移位寄存器），其余都会被 ORE 吃掉。
 *
 * 行读取器用 vTaskDelay 阻塞，所以只能从任务里调用。
 */

void     usart3_init(uint32_t baud);
void     usart3_write(const char *s, uint16_t len);
void     usart3_puts(const char *s);
void     usart3_flush(void);

/* 最多等待 timeout_ms 收一行 '\n' 结尾的内容。'\r' 会被去掉，
   dst 始终以 NUL 结尾。返回 1 = 收到一行，0 = 超时
   （dst 中是这期间已收到的内容，可能为空）。                            */
uint8_t  usart3_read_line(char *dst, uint16_t max, uint16_t timeout_ms);

/* 取出一个原始字节。超时返回 -1。ESP8266 的 '>' 发送提示符
   需要它，因为 '>' 后面没有换行。                                      */
int16_t  usart3_getc(uint16_t timeout_ms);

/* 环形缓冲中当前待处理的字节数（供诊断使用） */
uint16_t usart3_rx_pending(void);

#endif
