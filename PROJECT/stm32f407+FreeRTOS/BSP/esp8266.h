#ifndef __ESP8266_H
#define __ESP8266_H

#include <stdint.h>

/* ESP8266 AT 驱动（USART3 链路，默认 115200 8N1）
 *
 * 这里的函数都会在行读取器内部用 vTaskDelay 阻塞，所以只能由同一个
 * 任务调用（cloud 任务独占该模块——内部没有任何锁）。
 *
 * 上电初始化流程：
 *   AT -> ATE0（关回显）-> AT+CWMODE=1 -> AT+CWJAP -> AT+CIPMUX=0
 * 之后是 TCP：AT+CIPSTART、AT+CIPSEND=<n>，等待 '>'，发送载荷，
 * 等待 "SEND OK"。
 */

#define ESP_AT_BAUD      115200u

/* 一次 AT 往返：发送 "cmd\r\n"，收集各行，直到 wait1/wait2 之一出现
   或超时。返回 1 = 等到 wait1，2 = wait2，0 = 超时。resp（可为 NULL）
   接收最后一条非空行。                                               */
uint8_t esp_at(const char *cmd, const char *wait1, const char *wait2,
               uint16_t timeout_ms, char *resp, uint16_t resp_max);

/* 完整初始化流程，WiFi 已连上且 TCP 尚未打开时返回 1 */
uint8_t esp8266_init(const char *ssid, const char *pass);

/* 模块自报信息（"AT+GMR" 的第一行）——用来证明接线/波特率正确。
   只要模块回应过 AT 就返回 1。 */
uint8_t esp8266_probe(char *ver, uint16_t ver_max);

uint8_t esp8266_tcp_open(const char *host, uint16_t port);
uint8_t esp8266_tcp_send(const uint8_t *data, uint16_t len);
void    esp8266_tcp_close(void);

uint8_t esp8266_link_up(void);     /* 最近一次 TCP 发送/打开是否成功 */
void    esp8266_set_link(uint8_t up);

/* 在 AT 流上等待原始 token（用户进阶用法：检测 CONNACK） */
uint8_t esp_wait_token(const char *t1, const char *t2, uint16_t timeout_ms,
                       char *resp, uint16_t resp_max);

/* 1 = 模块至少回应过一次 AT（接线/波特率/跳线正常） */
uint8_t esp8266_module_ok(void);

/* 诊断：把每次失败的 AT 交互以
   "#AT-FAIL <cmd> => <最后一行>" 的形式镜像到 USART1，这样模块自己的
   应答（"DNS Fail" / "ERROR" / 静默）就能在串口镜像上看到。          */
void    esp8266_set_trace(uint8_t on);

/* AT+CIPDOMAIN 域名解析。有些手机热点会给模块分配一个它无法使用的
   DNS 服务器，而直接对原始 IP 做普通 TCP 却正常。成功时返回 1 并把
   ip（"a.b.c.d"，max >= 16）填好。                                    */
uint8_t esp8266_resolve(const char *host, char *ip, uint16_t max);

/* 非阻塞：取出一个以 "+IPD,<n>:<data>" 形式转发的 TCP 载荷。
   返回载荷长度（dst 中以 NUL 结尾），0 = 当前没有待处理数据。
   这些字节是在 AT 等待循环内部捕获的，所以发布过程中到达的下行
   数据不会丢失。                                                      */
uint16_t esp8266_poll_downlink(char *dst, uint16_t dst_max);

/* 丢弃所有已缓存的下行字节（在新的 CONNACK 之后调用）              */
void     esp8266_downlink_reset(void);

#endif
