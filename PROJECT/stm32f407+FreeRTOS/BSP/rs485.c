#include "rs485.h"
#include "stm32f4xx.h"
#include "FreeRTOS.h"
#include "task.h"

/* APB1 = 42 MHz。给定波特率的 BRR（和 usart3.c 用同一个公式）：
   USARTDIV = 42e6 / (16 * baud)，整数部分 | 小数部分（1/16，四舍五入）。
   19200  -> 136.72   -> 整数 136，小数 12 -> BRR = 0x88C（-0.02 %）
   115200 -> 22.7865  -> 整数 22， 小数 13 -> BRR = 0x16D（-0.11 %）       */
static uint32_t brr_for(uint32_t baud)
{
    uint32_t div16 = (uint32_t)((42000000u + baud / 2u) / baud);
    uint32_t mant  = div16 / 16u;
    uint32_t frac  = div16 % 16u;

    return (mant << 4) | (frac & 0x0Fu);
}

#define RS485_RE_PORT     GPIOG
#define RS485_RE_PIN      GPIO_Pin_8

#define RS485_RX_SIZE   256u
#define RS485_RX_MASK   (RS485_RX_SIZE - 1u)

static volatile uint8_t  s_rx_buf[RS485_RX_SIZE];
static volatile uint16_t s_rx_head;      /* 只由 ISR 写 */
static volatile uint16_t s_rx_tail;      /* 只由任务侧写 */
static volatile uint16_t s_err_ore;      /* 溢出错误次数（ISR 写）  */
static volatile uint16_t s_err_fe;       /* 帧格式 / 噪声错误次数   */

/* 1 = 发送（DE 有效），0 = 接收 */
static void rs485_set_tx(uint8_t on)
{
    if (on != 0u) RS485_RE_PORT->BSRRL = RS485_RE_PIN;
    else          RS485_RE_PORT->BSRRH = RS485_RE_PIN;
}

void rs485_init(uint32_t baud)
{
    GPIO_InitTypeDef gpio;

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOA | RCC_AHB1Periph_GPIOG, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART2, ENABLE);

    GPIO_PinAFConfig(GPIOA, GPIO_PinSource2, GPIO_AF_USART2);
    GPIO_PinAFConfig(GPIOA, GPIO_PinSource3, GPIO_AF_USART2);

    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin   = GPIO_Pin_2 | GPIO_Pin_3;
    gpio.GPIO_Mode  = GPIO_Mode_AF;
    gpio.GPIO_OType = GPIO_OType_PP;
    gpio.GPIO_PuPd  = GPIO_PuPd_UP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio);

    /* 方向脚：先输出低（接收），再切成输出，上电不会抢总线 */
    rs485_set_tx(0);
    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin   = RS485_RE_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_OUT;
    gpio.GPIO_OType = GPIO_OType_PP;
    gpio.GPIO_PuPd  = GPIO_PuPd_DOWN;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(RS485_RE_PORT, &gpio);

    USART2->CR1 = 0;
    USART2->BRR = brr_for(baud);
    (void)USART2->SR;
    (void)USART2->DR;              /* 丢掉上电时的线路噪声 */

    s_rx_head  = 0;
    s_rx_tail  = 0;
    s_err_ore  = 0;
    s_err_fe   = 0;

    NVIC_SetPriority(USART2_IRQn, 8u);
    NVIC_EnableIRQ(USART2_IRQn);
    USART2->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;
}

void rs485_flush(void)
{
    s_rx_tail = s_rx_head;
}

uint16_t rs485_rx_pending(void)
{
    return (uint16_t)((s_rx_head - s_rx_tail) & RS485_RX_MASK);
}

/* 线路错误计数，诊断用：ore = 数据没及时取走（软件丢字节），
   fe = 帧格式错（对端波特率不对 / A-B 反 / 干扰） */
void rs485_err_counts(uint16_t *ore, uint16_t *fe)
{
    if (ore != 0) *ore = s_err_ore;
    if (fe  != 0) *fe  = s_err_fe;
}

int16_t rs485_getc(uint16_t timeout_ms)
{
    TickType_t start = xTaskGetTickCount();
    TickType_t limit = pdMS_TO_TICKS(timeout_ms);

    for (;;)
    {
        if (s_rx_tail != s_rx_head)
        {
            const uint8_t ch = s_rx_buf[s_rx_tail];
            s_rx_tail = (uint16_t)((s_rx_tail + 1u) & RS485_RX_MASK);
            return (int16_t)ch;
        }
        if ((xTaskGetTickCount() - start) >= limit) return -1;
        vTaskDelay(1);
    }
}

/* 等一个 SR 标志，带次数上限：硬件不响应时不会把任务永远卡在这里 */
static uint8_t wait_flag(uint32_t flag)
{
    uint32_t guard = 0;

    while (((USART2->SR & flag) == 0u) && (++guard < 200000u)) { }
    return ((USART2->SR & flag) != 0u) ? 1u : 0u;
}

void rs485_send(const uint8_t *buf, uint16_t len)
{
    uint16_t i;

    if ((buf == 0) || (len == 0u)) return;

    rs485_flush();                 /* 自己发出去的回波和线路噪声都不要 */
    rs485_set_tx(1);

    /* DE 有效到收发器真正驱动 A/B 需要使能时间。留约 10 µs 再发起始位，
       对端看到的起始位下降沿才不会晚到 */
    { volatile uint32_t g; for (g = 0; g < 400u; g++) { } }

    for (i = 0; i < len; i++)
    {
        if (wait_flag(USART_SR_TXE) == 0u) break;
        USART2->DR = buf[i];
    }

    (void)wait_flag(USART_SR_TC);  /* 等最后一个字节移出线路 */
    rs485_set_tx(0);               /* 切回接收，马上能听到下一条请求 */
}

uint16_t rs485_read_frame(uint8_t *buf, uint16_t max,
                          uint16_t timeout_ms, uint16_t gap_ms)
{
    uint16_t n = 0;
    int16_t  c = rs485_getc(timeout_ms);

    if (c < 0) return 0;           /* 一个字节都没来 */

    for (;;)
    {
        if (n < max) buf[n++] = (uint8_t)c;
        c = rs485_getc(gap_ms);    /* 空闲超过 gap_ms：帧结束 */
        if (c < 0) break;
    }
    return n;
}

/* UART 中断：把每个字节放进环形缓冲，读 DR 即可清除所有错误标志
   （ORE/FE/NE/PE）——噪声再大的线路也绝不能把链路卡死。          */
void USART2_IRQHandler(void)
{
    uint32_t sr;
    uint8_t  ch;
    uint16_t next;

    for (;;)
    {
        sr = USART2->SR;
        if ((sr & (USART_SR_RXNE | USART_SR_ORE | USART_SR_FE |
                   USART_SR_NE | USART_SR_PE)) == 0u)
        {
            break;
        }

        if ((sr & USART_SR_ORE) != 0u)
        {
            if (s_err_ore < 0xFFFFu) s_err_ore++;
        }
        if ((sr & (USART_SR_FE | USART_SR_NE)) != 0u)
        {
            if (s_err_fe < 0xFFFFu) s_err_fe++;
        }

        ch   = (uint8_t)(USART2->DR & 0xFFu);
        next = (uint16_t)((s_rx_head + 1u) & RS485_RX_MASK);

        if (next != s_rx_tail)     /* 环形缓冲满：丢弃该字节 */
        {
            s_rx_buf[s_rx_head] = ch;
            s_rx_head = next;
        }
    }
}
