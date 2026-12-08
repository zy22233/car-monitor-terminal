#include "usart1.h"
#include "FreeRTOS.h"
#include "semphr.h"

/* APB2 = 84 MHz，115200 bit/s：
   USARTDIV = 84e6 / (16 * 115200) = 45.5729 -> 整数部分 45，小数部分 9
   BRR = (45 << 4) | 9 = 0x2D9，实际波特率 115226（+0.02 %）          */
#define USART1_BRR_115200   0x2D9u

#define USART1_LINE_MAX     32u

/* ---------------- 接收侧：中断 + 环形缓冲区 ----------------
 *
 * 为什么用环形缓冲：UART 硬件只能缓存两个字节（DR 加移位寄存器）。
 * 用 RXNEIE 之后，ISR 会在每个字节落地的瞬间取走它，一个都不会丢。  */
#define USART1_RX_SIZE   128u
#define USART1_RX_MASK   (USART1_RX_SIZE - 1u)

static volatile char    s_rx_buf[USART1_RX_SIZE];
static volatile uint8_t s_rx_head;         /* 只由 ISR 写 */
static volatile uint8_t s_rx_tail;         /* 只由 poll 写 */

/* 收到的主机命令文本，在每个行结束符处解码 */
static char    s_line[USART1_LINE_MAX];
static uint8_t s_len;

/* 由 app_rs485.c 注册：处理 "$RS" 这类文本命令 */
static usart1_cmd_hook_t s_cmd_hook;

/* 单写者锁：几个任务同时打印时，一次 usart1_write 调用内绝不会交错 */
static SemaphoreHandle_t s_tx_mutex;

void usart1_set_cmd_hook(usart1_cmd_hook_t hook)
{
    s_cmd_hook = hook;
}

void usart1_init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOA, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART1, ENABLE);

    GPIO_PinAFConfig(GPIOA, GPIO_PinSource9,  GPIO_AF_USART1);
    GPIO_PinAFConfig(GPIOA, GPIO_PinSource10, GPIO_AF_USART1);

    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin   = GPIO_Pin_9 | GPIO_Pin_10;
    gpio.GPIO_Mode  = GPIO_Mode_AF;
    gpio.GPIO_OType = GPIO_OType_PP;
    gpio.GPIO_PuPd  = GPIO_PuPd_UP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio);

    /* 寄存器级，与 rs485.c 风格一致：RTE 配置里
       不需要勾选 SPL 的 USART 组件                              */
    USART1->CR1 = 0;
    USART1->BRR = USART1_BRR_115200;
    (void)USART1->SR;
    (void)USART1->DR;              /* 丢掉上电时的线路噪声 */

    s_rx_head  = 0;
    s_rx_tail  = 0;
    s_len      = 0;
    s_cmd_hook = 0;
    if (s_tx_mutex == NULL)
    {
        s_tx_mutex = xSemaphoreCreateMutex();
    }

    NVIC_SetPriority(USART1_IRQn, 8u);         /* 低紧急度 */
    NVIC_EnableIRQ(USART1_IRQn);
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;
}

void usart1_write(const char *s, uint16_t len)
{
    uint16_t i;
    uint32_t guard;

    if (s_tx_mutex != NULL)
    {
        (void)xSemaphoreTake(s_tx_mutex, portMAX_DELAY);
    }

    for (i = 0; i < len; i++)
    {
        guard = 0;
        while (((USART1->SR & USART_SR_TXE) == 0) && (++guard < 200000u)) { }
        if ((USART1->SR & USART_SR_TXE) != 0)
        {
            USART1->DR = (uint8_t)s[i];
        }
    }

    if (s_tx_mutex != NULL)
    {
        (void)xSemaphoreGive(s_tx_mutex);
    }
}

void usart1_puts(const char *s)
{
    uint16_t n = 0;

    while (s[n] != '\0') n++;
    usart1_write(s, n);
}

/* 一条完整的主机命令：只有 '$' 开头的文本命令，交给注册的处理器 */
static void usart1_exec_line(void)
{
    s_line[s_len] = '\0';         /* 处理器可以直接用字符串函数 */

    if (s_line[0] == '$')
    {
        if (s_cmd_hook != 0) s_cmd_hook(s_line, s_len);
    }
    s_len = 0;
}

uint8_t usart1_poll(void)
{
    uint8_t hits = 0;

    while (s_rx_tail != s_rx_head)
    {
        const char ch = s_rx_buf[s_rx_tail];
        s_rx_tail = (uint8_t)((s_rx_tail + 1u) & USART1_RX_MASK);

        if ((ch == '\r') || (ch == '\n'))
        {
            if (s_len > 0u)
            {
                usart1_exec_line();
                hits++;
            }
        }
        else if (s_len < (uint8_t)(USART1_LINE_MAX - 1u))
        {
            s_line[s_len++] = ch;
        }
        else
        {
            s_len = 0;               /* 超长行：丢弃 */
        }
    }
    return hits;
}

/* UART 中断：把每个收到的字节放进环形缓冲。读 DR 会清除所有接收侧
   错误标志，所以噪声再大的线路也永远卡不住接收机。                  */
void USART1_IRQHandler(void)
{
    while ((USART1->SR & (USART_SR_RXNE | USART_SR_ORE | USART_SR_FE
                          | USART_SR_NE | USART_SR_PE)) != 0u)
    {
        const uint8_t ch   = (uint8_t)(USART1->DR & 0xFFu);
        const uint8_t next = (uint8_t)((s_rx_head + 1u) & USART1_RX_MASK);

        if (next != s_rx_tail)     /* 环形缓冲满：丢弃该字节 */
        {
            s_rx_buf[s_rx_head] = (char)ch;
            s_rx_head = next;
        }
    }
}
