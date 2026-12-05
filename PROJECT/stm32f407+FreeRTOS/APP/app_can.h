#ifndef __APP_CAN_H
#define __APP_CAN_H

#include "stm32f4xx.h"

/* 初始化 CAN1，跑一遍内部回环自检，然后创建接收任务 */
void    app_can_start(void);

/* 1 = 回环自检通过 */
uint8_t app_can_ok(void);

/* 最近一次自检的失败码（0 = 正常） */
uint8_t app_can_diag(void);

/* 给界面用的收发计数 */
void    app_can_counts(uint16_t *tx, uint16_t *rx);

#endif
