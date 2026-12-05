#ifndef _BEEP_H
#define _BEEP_H

#include "stm32f4xx.h"

void beep_init(void);

/* 蜂鸣器控制：高电平响、低电平停（见 beep.c 顶部注释） */
void beep_on(void);
void beep_off(void);

#endif

