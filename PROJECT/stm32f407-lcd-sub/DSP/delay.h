#ifndef _DELAY_H
#define _DELAY_H

#include "stm32f4xx.h"

//系统定时器初始化
int8_t delay_init(uint8_t sysclk);

//微妙延时
int8_t delay_us(uint32_t nus);

//毫妙延时
int8_t delay_ms(uint32_t nms);
#endif

