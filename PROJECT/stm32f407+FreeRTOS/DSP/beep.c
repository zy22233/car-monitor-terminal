#include "beep.h"
#include "board_port.h"

/* BEEP = PF8，高电平有效（两块板都是 NPN 三极管驱动）。
 *
 * 蓝板：自激式 "PWM Buzzer" 模块，给高电平就响。
 * 黄板：S8050 驱动裸喇叭 LS2，必须给方波才响，所以把 PF8 交给
 *       TIM13_CH1(AF9) 输出 2 kHz / 50% 占空比。TIM13 挂在 APB1，
 *       定时器时钟 84 MHz。
 */

#if BOARD_YELLOW

#define BEEP_PWM_ARR   500u        /* 1 MHz / 500 = 2 kHz */

void beep_init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOF, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM13, ENABLE);

    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin   = GPIO_Pin_8;
    gpio.GPIO_Mode  = GPIO_Mode_AF;
    gpio.GPIO_OType = GPIO_OType_PP;
    gpio.GPIO_PuPd  = GPIO_PuPd_NOPULL;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOF, &gpio);
    GPIO_PinAFConfig(GPIOF, GPIO_PinSource8, GPIO_AF_TIM13);

    TIM13->CR1   = 0;
    TIM13->PSC   = 84u - 1u;               /* 84 MHz -> 1 MHz */
    TIM13->ARR   = BEEP_PWM_ARR - 1u;
    TIM13->CCR1  = 0;                      /* 上电静音 */
    TIM13->CCMR1 = (6u << 4);              /* OC1 = PWM 模式 1 */
    TIM13->CCER  = TIM_CCER_CC1E;
    TIM13->EGR   = TIM_EGR_UG;
    TIM13->CR1   = TIM_CR1_ARPE | TIM_CR1_CEN;
}

void beep_on(void)
{
    TIM13->CCR1 = BEEP_PWM_ARR / 2u;
}

void beep_off(void)
{
    TIM13->CCR1 = 0;
}

#else   /* 蓝板：普通电平 */

void beep_init(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOF, ENABLE);

    GPIO_InitStructure.GPIO_Mode  = GPIO_Mode_OUT;
    GPIO_InitStructure.GPIO_Pin   = GPIO_Pin_8;
    GPIO_InitStructure.GPIO_OType = GPIO_OType_PP;
    GPIO_InitStructure.GPIO_PuPd  = GPIO_PuPd_UP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_100MHz;
    GPIO_Init(GPIOF, &GPIO_InitStructure);

    /* 上电先关掉，避免一通电就"嘀"一声 */
    GPIO_ResetBits(GPIOF, GPIO_Pin_8);
}

void beep_on(void)
{
    GPIO_SetBits(GPIOF, GPIO_Pin_8);
}

void beep_off(void)
{
    GPIO_ResetBits(GPIOF, GPIO_Pin_8);
}

#endif
