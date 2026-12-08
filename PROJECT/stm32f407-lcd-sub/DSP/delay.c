#include "delay.h"
#include "stm32f4xx.h"

static uint32_t cycles_per_us = 0;//1μs 里面有多少个 CPU 时钟周期

/* 初始化：使能 DWT 周期计数器，不占用 SysTick */
int8_t delay_init(uint8_t sysclk)
{
    if      (sysclk == 168) cycles_per_us = 168;
    else if (sysclk == 21)  cycles_per_us = 21;
    else                    cycles_per_us = SystemCoreClock / 1000000U;

    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk; //开启跟踪
    DWT->CYCCNT = 0;    //清零计数
    DWT->CTRL  |= DWT_CTRL_CYCCNTENA_Msk;  //开启DWT计数

    return 0;
}

/* 微秒延时：单次最大 25000us（避免 nus*168 溢出）*/
int8_t delay_us(uint32_t nus)
{
    uint32_t start  = DWT->CYCCNT;//记录延时开始那一刻的计数值 0
    uint32_t target = nus * cycles_per_us;//需要延时的时间，单位是 CPU 时钟周期

    //如果当前计数值 + 需要延时的时间 > 最大计数值，则需要等待溢出后再判断
    while ((DWT->CYCCNT - start) < target) { }

    return 0;
}

/* 毫秒延时：内部按 1ms 分段，无长度限制 */
int8_t delay_ms(uint32_t nms)
{
    while (nms--)
    {
        delay_us(1000);
    }
    return 0;
}
