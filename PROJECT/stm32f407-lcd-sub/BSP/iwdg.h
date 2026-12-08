#ifndef __IWDG_H
#define __IWDG_H

#include "stm32f4xx.h"

/* 独立看门狗（IWDG），时钟取自约 32 kHz 的 LSI。
 *
 * 看门狗跑在自己的时钟上，不管 CPU 在做什么都会一直计数——这正是它
 * 存在的意义。使用上只有一条规则：
 *
 *   只有在有证据证明系统健康时才喂狗。
 *   在定时器里喂、或在每个任务开头喂，都会让看门狗失去作用：
 *   卡死的任务仍然会被它的邻居喂饱。
 *
 * 决定何时喂狗的心跳方案见 APP/sysmon.c。
 */
void iwdg_init(uint32_t timeout_ms);
void iwdg_reload(void);

#endif
