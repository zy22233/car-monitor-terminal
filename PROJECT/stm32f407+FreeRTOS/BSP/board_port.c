#include "board_port.h"

/* 把与 CAN1(PD0/PD1) 共用 FSMC 数据线的器件全部置为不选中，
 * 并关掉 NRF24L01（它的 IRQ 会拉 PG8 = RS485_RE）。
 * 必须在 can1_init() / rs485_init() 之前调用。 */
void board_port_init(void)
{
#if BOARD_YELLOW
    GPIO_InitTypeDef gpio;

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOB |
                           RCC_AHB1Periph_GPIOD |
                           RCC_AHB1Periph_GPIOG, ENABLE);

    GPIO_StructInit(&gpio);
    gpio.GPIO_Mode  = GPIO_Mode_OUT;
    gpio.GPIO_OType = GPIO_OType_PP;
    gpio.GPIO_PuPd  = GPIO_PuPd_NOPULL;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;

    /* PG12 = LCD_CS(FSMC_NE4)、PG10 = SRAM CE(FSMC_NE3)：置高 = 不选中；
       PG6 = NRF_CE 置低、PG7 = NRF_CS 置高 = 无线模块不工作。
       注意不要碰 PG8（RS485_RE）和 PG9（DHT11）。 */
    gpio.GPIO_Pin = GPIO_Pin_12 | GPIO_Pin_10 | GPIO_Pin_7 | GPIO_Pin_6;
    GPIO_Init(GPIOG, &gpio);
    GPIO_SetBits(GPIOG, GPIO_Pin_12 | GPIO_Pin_10 | GPIO_Pin_7);
    GPIO_ResetBits(GPIOG, GPIO_Pin_6);

    /* PB15 = LCD 背光：主板工程不用屏，关掉 */
    gpio.GPIO_Pin = GPIO_Pin_15;
    GPIO_Init(GPIOB, &gpio);
    GPIO_ResetBits(GPIOB, GPIO_Pin_15);

    /* PD4 = FSMC_NOE、PD5 = FSMC_NWE：空闲为高，LCD/SRAM 不会驱动
       D2/D3(PD0/PD1)，CAN1 收发不受干扰 */
    gpio.GPIO_Pin = GPIO_Pin_4 | GPIO_Pin_5;
    GPIO_Init(GPIOD, &gpio);
    GPIO_SetBits(GPIOD, GPIO_Pin_4 | GPIO_Pin_5);
#endif
}
