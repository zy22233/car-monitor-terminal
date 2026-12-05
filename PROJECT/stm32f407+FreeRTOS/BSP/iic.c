#include "iic.h"
#include "delay.h"
#include "FreeRTOS.h"
#include "semphr.h"

static SemaphoreHandle_t s_lock = NULL;

#define SCL_H()   GPIO_WriteBit(IIC_SCL_PORT, IIC_SCL_PIN, Bit_SET)
#define SCL_L()   GPIO_WriteBit(IIC_SCL_PORT, IIC_SCL_PIN, Bit_RESET)
#define SDA_H()   GPIO_WriteBit(IIC_SDA_PORT, IIC_SDA_PIN, Bit_SET)
#define SDA_L()   GPIO_WriteBit(IIC_SDA_PORT, IIC_SDA_PIN, Bit_RESET)
#define SDA_IN()  GPIO_ReadInputDataBit(IIC_SDA_PORT, IIC_SDA_PIN)

static void dly(void)
{
    delay_us(IIC_DELAY_US);
}

void iic_init(void)
{
    GPIO_InitTypeDef gpio;

    if (s_lock == NULL)
    {
        s_lock = xSemaphoreCreateMutex();
    }

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOB, ENABLE);

    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin   = IIC_SCL_PIN | IIC_SDA_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_OUT;
    gpio.GPIO_OType = GPIO_OType_OD;
    gpio.GPIO_PuPd  = GPIO_PuPd_UP;
    gpio.GPIO_Speed = GPIO_Speed_25MHz;
    GPIO_Init(IIC_SCL_PORT, &gpio);

    SCL_H();
    SDA_H();
}

void iic_bus_recover(void)
{
    uint8_t i;

    SDA_H();
    for (i = 0; i < 9; i++)
    {
        SCL_L(); delay_us(2);
        SCL_H(); delay_us(2);
    }
    iic_stop();
}

void iic_start(void)
{
    SDA_H(); SCL_H(); dly();
    SDA_L(); dly();
    SCL_L(); dly();
}

void iic_stop(void)
{
    SCL_L(); SDA_L(); dly();
    SCL_H(); dly();
    SDA_H(); dly();
}

uint8_t iic_write_byte(uint8_t byte)
{
    uint8_t i, ack;

    for (i = 0; i < 8; i++)
    {
        if (byte & 0x80) SDA_H(); else SDA_L();
        byte <<= 1;
        dly();
        SCL_H(); dly();
        SCL_L(); dly();
    }
    SDA_H();
    dly();
    SCL_H(); dly();
    ack = SDA_IN();
    SCL_L(); dly();
    return ack;
}

uint8_t iic_read_byte(uint8_t ack)
{
    uint8_t i, data = 0;

    SDA_H();
    for (i = 0; i < 8; i++)
    {
        dly();
        SCL_H(); dly();
        data <<= 1;
        if (SDA_IN()) data |= 1;
        SCL_L();
    }
    if (ack) SDA_L(); else SDA_H();
    dly();
    SCL_H(); dly();
    SCL_L(); dly();
    SDA_H();
    return data;
}

/* 返回 0 = 正常 */
uint8_t iic_write_reg(uint8_t dev, uint8_t reg, uint8_t val)
{
    uint8_t err = 0;

    if (!iic_lock(200)) return 1;
    iic_start();
    if (iic_write_byte(dev) != 0) err = 1;
    if (!err && iic_write_byte(reg) != 0) err = 2;
    if (!err && iic_write_byte(val) != 0) err = 3;
    iic_stop();
    iic_unlock();
    return err;
}

/* 返回 0 = 正常 */
uint8_t iic_read_regs(uint8_t dev, uint8_t reg, uint8_t *buf, uint16_t len)
{
    uint16_t i;
    uint8_t err = 0;

    if (!iic_lock(200)) return 1;
    iic_start();
    if (iic_write_byte(dev) != 0) err = 1;
    if (!err && iic_write_byte(reg) != 0) err = 2;

    if (!err)
    {
        iic_start();
        if (iic_write_byte((uint8_t)(dev | 0x01)) != 0) err = 3;
        for (i = 0; i < len && !err; i++)
        {
            buf[i] = iic_read_byte((uint8_t)(i + 1 < len));
        }
    }
    iic_stop();
    iic_unlock();
    return err;
}

int iic_lock(uint32_t timeout_ms)
{
    if (s_lock == NULL) return 1;
    return (xSemaphoreTake(s_lock, pdMS_TO_TICKS(timeout_ms)) == pdTRUE) ? 1 : 0;
}

void iic_unlock(void)
{
    if (s_lock != NULL) xSemaphoreGive(s_lock);
}
