#ifndef __BOARD_PORT_H
#define __BOARD_PORT_H

#include "stm32f4xx.h"

/* ===================================================================
 * 主板工程板型适配（蓝板 / 黄板）
 * ===================================================================
 *
 * 两块板同一套设计，下列接法完全一致，固件不需要改：
 *   按键 PA0/PE2/PE3/PE4、PA5 = RP1 电位器(ADC1_IN5)、
 *   PB8/PB9 软 I2C(MPU6050 + OLED)、PB3/PB4/PB5 = SPI1 + PB14 = F_CS、
 *   PB10/PB11 = USART3(ESP8266)、PA9/PA10 = USART1、
 *   PA2/PA3 + PG8 = RS485、PD0/PD1 = CAN1、PG9 = DHT11、
 *   PF9/PF10 = LED0/LED1、PF8 = BEEP、MPU6050 AD0 = GND(0x68)。
 *
 * 黄板与蓝板只有 4 处不同，都在这里处理：
 *
 * 1) PD0/PD1 既是 CAN1 又是 FSMC_D2/D3。黄板贴了 TFT LCD 模块
 *    (CS = PG12/FSMC_NE4，背光 PB15) 和 SRAM(CE = PG10/FSMC_NE3)，
 *    共用这组数据线。board_port_init() 在 CAN1 初始化之前把所有
 *    FSMC 器件置成"不选中 + 读写线空闲"，防止它们驱动 PD0/PD1。
 *
 * 2) 黄板 PG8 除了 RS485_RE 还接 NRF24L01 的 IRQ(经 R56 1K)。
 *    board_port_init() 把 NRF_CE(PG6) 拉低、NRF_CS(PG7) 拉高，
 *    模块永不触发中断，方向脚不受干扰。
 *
 * 3) 踏板模拟源两板不同（2026-12-06 依原理图核对，修正此前"PF6 未走线"的错误记录）：
 *      蓝板  PF6 = LIGHT_SENSOR（板载光敏，经 R78 1K），PF7 未引出；
 *            另有 50Pin 排针把 STM_ADC(33/34) 与 LIGHT_SENSOR(35/36) 引出，
 *            所以蓝板可以插外接电位器。
 *      黄板  PF6 = GBC_KEY（游戏手柄按键），PF7 = LIGHT_SENSOR（板载光敏
 *            LS1 + R22 10K + R24 1K）；且黄板没有 50Pin 扩展排针
 *            （连接器只有 J1/P9/P3~P8/P10 和 3 组 Header 3X2），
 *            外接电位器无处可插，只能飞线到 MCU 的 PF7(19 脚) 或 PF6(18 脚)。
 *    固件固定使用 PF7 板载光敏；外接电位器通道已随蓝板方案删除。
 *
 * 4) 黄板蜂鸣器是 S8050 驱动的裸喇叭 LS2，必须给方波才响；
 *    蓝板是自激式"PWM Buzzer"，给电平就行。见 DSP/beep.c。
 *
 * 依据：Cortex-M4开发板（蓝色）.pdf / Cortex-M4开发板（黄色）.pdf
 * =================================================================== */

/* 1 = 黄板，0 = 蓝板（原设计） */
#define BOARD_YELLOW            1


/* 在 can1_init() / rs485_init() 之前调用一次。 */
void board_port_init(void);

#endif
