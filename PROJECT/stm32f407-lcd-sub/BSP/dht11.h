#ifndef __DHT11_H
#define __DHT11_H

#include "stm32f4xx.h"

/* DHT11 数据引脚：本板上是 PG9（与 DCMI_PWDN 共用，摄像头未使用） */
#define DHT11_PORT            GPIOG
#define DHT11_PIN             GPIO_Pin_9

void   dht11_init(void);

/* 原始读取：buf[0]=湿度整数，[1]=湿度小数，[2]=温度整数，[3]=温度小数，[4]=校验和
   返回 0 = 正常，负数 = 错误码                                    */
int8_t dht11_read(uint8_t buf[5]);

/* 换算后的读取：温度单位为 0.1 C，湿度单位为 %RH
   返回 0 = 正常                                                     */
int8_t dht11_read_th(int16_t *temp_d10, uint8_t *humi_pct);

#endif
