#ifndef __IIC_H
#define __IIC_H

#include "stm32f4xx.h"

/* 板上 IIC_SCL/IIC_SDA = PB8/PB9，开漏 + 上拉 */
#define IIC_SCL_PORT      GPIOB
#define IIC_SCL_PIN       GPIO_Pin_8
#define IIC_SDA_PORT      GPIOB
#define IIC_SDA_PIN       GPIO_Pin_9
#define IIC_DELAY_US      2

void    iic_init(void);
void    iic_bus_recover(void);

void    iic_start(void);
void    iic_stop(void);
uint8_t iic_write_byte(uint8_t byte);          /* 0 = 收到 ACK */
uint8_t iic_read_byte(uint8_t ack);            /* ack = 1 -> 发送 ACK */

uint8_t iic_write_reg(uint8_t dev, uint8_t reg, uint8_t val);
uint8_t iic_read_regs(uint8_t dev, uint8_t reg, uint8_t *buf, uint16_t len);

int     iic_lock(uint32_t timeout_ms);         /* 1 = 拿到总线 */
void    iic_unlock(void);

#endif
