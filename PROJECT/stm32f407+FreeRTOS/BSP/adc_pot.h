#ifndef __ADC_POT_H
#define __ADC_POT_H

#include "stm32f4xx.h"

/* ---- 通道 1：板上电位器 RP1，PA5 = ADC1_IN5，模拟车速 ---- */
void     adc_pot_init(void);
uint16_t adc_pot_read_mv(void);        /* 0..3300 mV，8 次平均 */

/* ---- 通道 2：油门电位器，PF6 = ADC3_IN4（排针第 33 脚）----
   电位器由 3.3V 供电，实测原始量程为 0..4095。
   两端各留一点余量，避免机械限位处的抖动让百分比来回跳。      */
#define THROTTLE_RAW_MIN   20          /* 踏板松开 */
#define THROTTLE_RAW_MAX   4075        /* 踏板踩到底 */

void     adc_throttle_init(void);
uint16_t adc_throttle_read_raw(void);  /* 0..4095，8 次平均             */
uint8_t  adc_throttle_read_pct(void);  /* 读取并换算，一次调用完成      */
uint8_t  adc_throttle_pct_of(uint16_t raw); /* 把原始采样换算成 0..100 % */

#endif
