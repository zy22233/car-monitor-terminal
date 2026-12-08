#ifndef __ADC_POT_H
#define __ADC_POT_H

#include "stm32f4xx.h"

/* ---- 通道 1：板上电位器 RP1，PA5 = ADC1_IN5，模拟车速 ---- */
void     adc_pot_init(void);
uint16_t adc_pot_read_mv(void);        /* 0..3300 mV，8 次平均 */

/* ---- 通道 2：PF7 / ADC3_IN5，黄板板载光敏 LS1（光照强度 0..100 %）----
   外接电位器方案（蓝板 PF6 / ADC3_IN4）已随蓝板一起删除。

   MIN/MAX 是把原始采样映射成 0..100 % 的两端。光敏不是 0..4095 满量程：
   先用 $ADC 命令看实际最小/最大值，再改这两个常量。                */

/* 黄板光敏接法（原理图 p5）：VDD3V3 - R22 10K - 节点 - LS1 - GND，
   节点再经 R24 1K 到 PF7。LS1 是反偏光电二极管：光照越强，反向电流
   越大，节点电压被拉得越低 —— 原始值随光照增大而减小。
   所以 1 = 反向映射（越亮百分比越大），0 = 正向映射（电位器用）。 */
#define THROTTLE_INVERT    1

/* 光敏时：MIN = 最亮时的原始值（低），MAX = 全黑时的原始值（高）。
   2026-12-06 黄#2 实测（$ADC 连采）：
     环境光未遮 raw ≈ 749，手指遮住 ≈ 920，贴胶带全遮 ≈ 1092。
   跨度只有 340 counts —— R22=10K 上拉配光电二极管，电流小，
   动态范围天生就窄，百分比分辨率约 1%/3.5 counts。          */
#define THROTTLE_RAW_MIN   740         /* 对应线性 0 %  → 反向 100 %（最亮） */
#define THROTTLE_RAW_MAX   1100        /* 对应线性 100 % → 反向 0 %（全黑）  */

void     adc_throttle_init(void);
uint16_t adc_throttle_read_raw(void);  /* 0..4095，8 次平均             */
uint8_t  adc_throttle_read_pct(void);  /* 读取并换算，一次调用完成      */
uint8_t  adc_throttle_pct_of(uint16_t raw); /* 把原始采样换算成 0..100 % */

#endif
