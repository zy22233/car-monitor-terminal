#include "usart3.h"
#include "stm32f4xx.h"
#include "FreeRTOS.h"
#include "task.h"

/* APB1 = 42 MHz。给定波特率的 BRR：
   USARTDIV = 42e6 / (16 * baud)，整数部分 | 小数部分（1/16，四舍五入）。
   115200 -> 22.7865 -> 整数 22，小数 13 -> BRR = 0x16D（-0.11 %）
   9600   -> 273.4375 -> 整数 273，小数 7 -> BRR = 0x1117
   （这个公式让驱动在模块被固定在旧固件的默认波特率时也能用）        */
static uint32_t brr_for(uint32_t baud)
{
    uint32_t div16 = (uint32_t)((42000000u + baud / 2u) / baud);
    uint32_t mant  = div16 / 16u;
    uint32_t frac  = div16 % 16u;

    return (mant << 4) | (frac & 0x0Fu);
}

#define USART3_RX_SIZE   256u
#define USART3_RX_MASK   (USART3_RX_SIZE - 1u)

static volatile char     s_rx_buf[USART3_RX_SIZE];
static volatile uint16_t s_rx_head;      /* 只由 ISR 写 */
static volatile uint16_t s_rx_tail;      /* 只由任务侧写 */

void usart3_init(uint32_t baud)
{
    GPIO_InitTypeDef gpio;

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOB, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART3, ENABLE);

    GPIO_PinAFConfig(GPIOB, GPIO_PinSource10, GPIO_AF_USART3);
    GPIO_PinAFConfig(GPIOB, GPIO_PinSource11, GPIO_AF_USART3);

    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin   = GPIO_Pin_10 | GPIO_Pin_11;
    gpio.GPIO_Mode  = GPIO_Mode_AF;
    gpio.GPIO_OType = GPIO_OType_PP;
    gpio.GPIO_PuPd  = GPIO_PuPd_UP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOB, &gpio);

    USART3->CR1 = 0;
    USART3->BRR = brr_for(baud);
    (void)USART3->SR;
    (void)USART3->DR;

    s_rx_head = 0;
    s_rx_tail = 0;

    NVIC_SetPriority(USART3_IRQn, 8u);
    NVIC_EnableIRQ(USART3_IRQn);
    USART3->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;
}

void usart3_write(const char *s, uint16_t len)
{
    uint16_t i;
    uint32_t guard;

    for (i = 0; i < len; i++)
    {
        guard = 0;
        while (((USART3->SR & USART_SR_TXE) == 0) && (++guard < 200000u)) { }
        if ((USART3->SR & USART_SR_TXE) != 0)
        {
            USART3->DR = (uint8_t)s[i];
        }
    }
}

void usart3_puts(const char *s)
{
    uint16_t n = 0;

    while (s[n] != '\0') n++;
    usart3_write(s, n);
}

void usart3_flush(void)
{
    s_rx_tail = s_rx_head;
}

uint16_t usart3_rx_pending(void)
{
    return (uint16_t)((s_rx_head - s_rx_tail) & USART3_RX_MASK);
}

int16_t usart3_getc(uint16_t timeout_ms)
{
    TickType_t start = xTaskGetTickCount();
    TickType_t limit = pdMS_TO_TICKS(timeout_ms);

    for (;;)
    {
        if (s_rx_tail != s_rx_head)
        {
            const char ch = s_rx_buf[s_rx_tail];
            s_rx_tail = (uint16_t)((s_rx_tail + 1u) & USART3_RX_MASK);
            return (int16_t)(uint8_t)ch;
        }
        if ((xTaskGetTickCount() - start) >= limit) return -1;
        vTaskDelay(1);
    }
}

uint8_t usart3_read_line(char *dst, uint16_t max, uint16_t timeout_ms)
{
    uint16_t n = 0;
    TickType_t start = xTaskGetTickCount();
    TickType_t limit = pdMS_TO_TICKS(timeout_ms);

    if ((dst == 0) || (max == 0u)) return 0;

    for (;;)
    {
        while (s_rx_tail != s_rx_head)
        {
            const char ch = s_rx_buf[s_rx_tail];
            s_rx_tail = (uint16_t)((s_rx_tail + 1u) & USART3_RX_MASK);

            if (ch == '\n')
            {
                /* 去掉模块留下的行尾 '\r' */
                if ((n > 0u) && (dst[n - 1u] == '\r')) n--;
                dst[n] = '\0';
                return 1;
            }
            if (ch == '\r') continue;
            if (n < (uint16_t)(max - 1u))
            {
                dst[n++] = ch;
            }
        }

        if ((xTaskGetTickCount() - start) >= limit)
        {
            dst[n] = '\0';
            return 0;
        }
        vTaskDelay(1);
    }
}

/* UART 中断：把每个字节放进环形缓冲，读 DR 即可清除所有错误标志
   （ORE/FE/NE/PE）——噪声再大的线路也绝不能把链路卡死。          */
void USART3_IRQHandler(void)
{
    while ((USART3->SR & (USART_SR_RXNE | USART_SR_ORE | USART_SR_FE
                          | USART_SR_NE | USART_SR_PE)) != 0u)
    {
        const uint8_t  ch   = (uint8_t)(USART3->DR & 0xFFu);
        const uint16_t next = (uint16_t)((s_rx_head + 1u) & USART3_RX_MASK);

        if (next != s_rx_tail)     /* 环形缓冲满：丢弃该字节 */
        {
            s_rx_buf[s_rx_head] = (char)ch;
            s_rx_head = next;
        }
    }
}
