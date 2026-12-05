#ifndef __KEY_SCAN_H
#define __KEY_SCAN_H

#include "stm32f4xx.h"

/* 按键事件: 0 = 无事件, 1~4 对应 KEY0~KEY3 (与 key.h 的键值一致) */
#define KEY_EVT_NONE   0
#define KEY_EVT_KEY0   1
#define KEY_EVT_KEY1   2
#define KEY_EVT_KEY2   3
#define KEY_EVT_KEY3   4

void    key_scan_init(void);
uint8_t key_scan_poll(void);   /* 放在 10~20ms 的任务/定时器里调用, 不阻塞 */

#endif
