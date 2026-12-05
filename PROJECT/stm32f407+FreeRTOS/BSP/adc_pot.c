#include "adc_pot.h"

/* 寄存器级 ADC 初始化，不需要额外的 SPL 组件。
 *
 * ch1: PA5  = ADC1_IN5  -> 板上电位器 RP1（模拟车速）
 * ch2: PF6  = ADC3_IN4  -> 排针第 33 脚（模拟油门踏板）
 *
 * PF6 上还接着板载光敏分压电路（R76 10K + 光敏二极管，经 R78 1K）。
 * 这部分一直连通，所以接在第 33 脚上的电位器会被轻微加载：原始量程
 * 因此被压缩，这就是下面 THROTTLE_RAW_MIN/MAX 的由来。
 * 观察 adc_throttle_read_raw() 的输出后再微调这两个数值。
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

/* ------------------------- 通道 2：油门 ------------------------- */

void adc_throttle_init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOF, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_ADC3, ENABLE);

    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin  = GPIO_Pin_6;
    gpio.GPIO_Mode = GPIO_Mode_AN;
    gpio.GPIO_PuPd = GPIO_PuPd_NOPULL;
    GPIO_Init(GPIOF, &gpio);

    ADC3->CR1 = 0;
    ADC3->CR2 = 0;
    ADC3->SQR1 = 0;
    ADC3->SQR3 = 4;                     /* 通道 4 */
    ADC3->SMPR2 |= ADC_SMPR2_SMP4;      /* 480 个周期 */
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

    if (raw <= THROTTLE_RAW_MIN) return 0;
    if (raw >= THROTTLE_RAW_MAX) return 100;

    pct = ((int32_t)(raw - THROTTLE_RAW_MIN) * 100) /
          (int32_t)(THROTTLE_RAW_MAX - THROTTLE_RAW_MIN);

    return (uint8_t)pct;
}

uint8_t adc_throttle_read_pct(void)
{
    return adc_throttle_pct_of(adc_throttle_read_raw());
}
