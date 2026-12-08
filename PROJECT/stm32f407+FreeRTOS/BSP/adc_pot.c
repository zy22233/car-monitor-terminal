#include "adc_pot.h"
#include "board_port.h"

/* Second analog channel: PF7 / ADC3_IN5 = on-board light sensor LS1.
   The blue-board external potentiometer path (PF6 / ADC3_IN4) was removed
   together with the blue board itself: the yellow board has no 50-pin
   header, and its PF6 is wired to GBC_KEY instead.                      */
#define THROTTLE_PIN       GPIO_Pin_7
#define THROTTLE_CHANNEL   5u
#define THROTTLE_SMPR      ADC_SMPR2_SMP5

/* 寄存器级 ADC 初始化，不需要额外的 SPL 组件。
 *
 * ch1: PA5 = ADC1_IN5 -> 板上电位器 RP1（模拟车速）
 * ch2: PF7 / ADC3_IN5 -> 板载光敏 LS1 + R22 10K + R24 1K（光照强度）
 *
 * 光敏是分压输出，原始量程取决于环境光和 R22，不是 0..4095 满量程。
 * 用 $ADC 命令观察 adc_throttle_read_raw() 的实际最小/最大值，
 * 再改 adc_pot.h 里的 THROTTLE_RAW_MIN / THROTTLE_RAW_MAX。
 */

void adc_pot_init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOA, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_ADC1, ENABLE);

    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin  = GPIO_Pin_5;
    gpio.GPIO_Mode = GPIO_Mode_AN;
    gpio.GPIO_PuPd = GPIO_PuPd_NOPULL;
    GPIO_Init(GPIOA, &gpio);

    ADC->CCR &= ~ADC_CCR_ADCPRE;
    ADC->CCR |=  ADC_CCR_ADCPRE_0;      /* PCLK2/4 = 21MHz */

    ADC1->CR1 = 0;
    ADC1->CR2 = 0;
    ADC1->SQR1 = 0;
    ADC1->SQR3 = 5;                     /* 通道 5 */
    ADC1->SMPR2 |= ADC_SMPR2_SMP5;      /* 480 个周期（SMP5=0b111） */
    ADC1->CR2 |= ADC_CR2_ADON;

    { volatile uint32_t i; for (i = 0; i < 20000; i++) { } }   /* 等待稳定 */
}

uint16_t adc_pot_read_mv(void)
{
    uint32_t sum = 0;
    uint8_t  i;
    uint32_t guard;

    for (i = 0; i < 8; i++)
    {
        ADC1->CR2 |= ADC_CR2_SWSTART;

        /* 有上限的等待。这里若无限自旋等 EOC 会致命：万一某次转换
           始终完不成，传感器任务就再也返回不了，它的心跳停止，
           看门狗监控会判定它被饿死 -> 大约 11 s 的重启循环。      */
        guard = 0;
        while (((ADC1->SR & ADC_SR_EOC) == 0) && (++guard < 200000u)) { }

        if ((ADC1->SR & ADC_SR_EOC) == 0)
        {
            ADC1->CR2 &= ~ADC_CR2_ADON;     /* 重新武装卡死的 ADC */
            ADC1->CR2 |=  ADC_CR2_ADON;
            break;
        }
        sum += ADC1->DR & 0x0FFF;
    }
    return (uint16_t)((sum / 8) * 3300 / 4095);
}

/* ------------------------- 通道 2：光照强度 ------------------------- */

void adc_throttle_init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOF, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_ADC3, ENABLE);

    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin  = THROTTLE_PIN;
    gpio.GPIO_Mode = GPIO_Mode_AN;
    gpio.GPIO_PuPd = GPIO_PuPd_NOPULL;
    GPIO_Init(GPIOF, &gpio);

    ADC3->CR1 = 0;
    ADC3->CR2 = 0;
    ADC3->SQR1 = 0;
    ADC3->SQR3 = THROTTLE_CHANNEL;                     /* 通道 4 或 5 */
    ADC3->SMPR2 |= THROTTLE_SMPR;      /* 480 个周期 */
    ADC3->CR2 |= ADC_CR2_ADON;

    { volatile uint32_t i; for (i = 0; i < 20000; i++) { } }   /* 等待稳定 */
}

uint16_t adc_throttle_read_raw(void)
{
    uint32_t sum = 0;
    uint8_t  i;
    uint32_t guard;

    for (i = 0; i < 8; i++)
    {
        ADC3->CR2 |= ADC_CR2_SWSTART;

        guard = 0;                          /* 与 ADC1 相同的有限等待 */
        while (((ADC3->SR & ADC_SR_EOC) == 0) && (++guard < 200000u)) { }

        if ((ADC3->SR & ADC_SR_EOC) == 0)
        {
            ADC3->CR2 &= ~ADC_CR2_ADON;
            ADC3->CR2 |=  ADC_CR2_ADON;
            break;
        }
        sum += ADC3->DR & 0x0FFF;
    }
    return (uint16_t)(sum / 8);
}

uint8_t adc_throttle_pct_of(uint16_t raw)
{
    int32_t pct;

    if (raw <= THROTTLE_RAW_MIN)      pct = 0;
    else if (raw >= THROTTLE_RAW_MAX) pct = 100;
    else
    {
        pct = ((int32_t)(raw - THROTTLE_RAW_MIN) * 100) /
              (int32_t)(THROTTLE_RAW_MAX - THROTTLE_RAW_MIN);
    }

#if (THROTTLE_INVERT != 0)
    pct = 100 - pct;          /* 原始值随光照增大而减小，百分比反向 */
#endif

    return (uint8_t)pct;
}

uint8_t adc_throttle_read_pct(void)
{
    return adc_throttle_pct_of(adc_throttle_read_raw());
}
