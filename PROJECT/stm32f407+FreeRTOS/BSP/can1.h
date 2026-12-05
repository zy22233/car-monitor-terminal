#ifndef __CAN1_H
#define __CAN1_H

#include "stm32f4xx.h"

/* 本板上的 CAN1：PD0 = CAN1_RX，PD1 = CAN1_TX，TJA1050 收发器。
   250 kbit/s，29 位扩展标识符（J1939 风格）。
   板载 TFT 通过 FSMC_D2/D3 与 PD0/PD1 复用，但这里不用它
   （控制器的空闲状态下 LCD 数据引脚保持高阻）。                        */

#define CAN1_MODE_NORMAL      0
#define CAN1_MODE_LOOPBACK    1

void    can1_init(uint8_t mode);

/* 扩展 id，最多 8 个数据字节；1 = 已入队，0 = 超时/邮箱忙 */
uint8_t can1_send(uint32_t id, const uint8_t *data, uint8_t len);

/* 1 = 读到了一帧，0 = FIFO 为空 */
uint8_t can1_receive(uint32_t *id, uint8_t *data, uint8_t *len);

/* 运行计数器 */
void    can1_counts(uint16_t *tx, uint16_t *rx);

/* 内部回环自检：8 帧，1 = 全部正确回传 */
uint8_t can1_selftest(void);

/* 最近一次自检失败码：0 正常，1 初始化超时，2 卡在初始化，
   3 发送邮箱忙，4 没有回环帧，5 接收线一直停在显性 */
uint8_t can1_diag(void);

/* 0 = 正常，1 = 错误被动，2 = 总线关闭（通常是：没有其他节点回 ACK） */
uint8_t can1_bus_state(void);

/* 因邮箱 0 仍忙而被拒绝的帧数 */
uint16_t can1_tx_fail_count(void);

#endif
