#include "usart1.h"
#include "can1.h"          /* 主机的 "T" 命令会变成真正的总线帧 */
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
 * 一条 3..17 字节的主机命令会在约 1.5 ms 内到达，所以只每 10 ms 轮询
 * 一次的任务总是会溢出，丢掉这一行的尾部——在这里实测到的现象就是
 * "Z0\r" 永远得不到应答，而 32 字节的突发数据会让 RXNE/ORE 一直置位。
 * 用 RXNEIE 之后，ISR 会在每个字节落地的瞬间取走它，一个都不会丢。  */
#define USART1_RX_SIZE   128u
#define USART1_RX_MASK   (USART1_RX_SIZE - 1u)

static volatile char    s_rx_buf[USART1_RX_SIZE];
static volatile uint8_t s_rx_head;         /* 只由 ISR 写 */
static volatile uint8_t s_rx_tail;         /* 只由 poll 写 */

static const char s_hex[] = "0123456789ABCDEF";

/* 收到的主机命令文本，在每个行结束符处解码 */
static char    s_line[USART1_LINE_MAX];
static uint8_t s_len;

/* 由 app_can.c 注册，通常是 j1939_on_rx */
static usart1_rx_hook_t s_rx_hook;

/* 由 app_blackbox.c 注册：处理 "$BB" 这类文本命令。
   另一个槽位给 app_rs485.c 的 "$RS"，第三个给 app_sensors.c 的 "$ADC"，
   各模块各管各的命令前缀。 */
#define USART1_CMD_HOOKS   3u
static usart1_cmd_hook_t s_cmd_hooks[USART1_CMD_HOOKS];

/* 单写者锁：镜像（j1939 任务）、命令应答（can 任务）和黑匣子导出
   （blackbox 任务）在一次 usart1_write 调用内绝不能交错。这里用互斥
   量（而不是自旋锁），因为黑匣子任务优先级更低：FreeRTOS 的互斥量
   支持优先级继承，所以高优先级的镜像发送不会饿死低优先级的导出，
   也就不会把系统锁死。                                               */
static SemaphoreHandle_t s_tx_mutex;

void usart1_set_rx_hook(usart1_rx_hook_t hook)
{
    s_rx_hook = hook;
}

void usart1_set_cmd_hook(usart1_cmd_hook_t hook)
{
    s_cmd_hooks[0] = hook;
}

void usart1_add_cmd_hook(usart1_cmd_hook_t hook)
{
    uint8_t i;

    if (hook == 0) return;
    for (i = 1u; i < USART1_CMD_HOOKS; i++)
    {
        if (s_cmd_hooks[i] == 0)
        {
            s_cmd_hooks[i] = hook;
            return;
        }
    }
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

    /* 寄存器级，与 adc_pot.c / can1.c 风格一致：RTE 配置里
       不需要勾选 SPL 的 USART 组件                              */
    USART1->CR1 = 0;
    USART1->BRR = USART1_BRR_115200;
    (void)USART1->SR;
    (void)USART1->DR;              /* 丢掉上电时的线路噪声 */

    s_rx_head = 0;
    s_rx_tail = 0;
    s_len     = 0;
    s_rx_hook = 0;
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

void usart1_mirror_can(uint32_t id, const uint8_t *data, uint8_t len)
{
    char    buf[USART1_LINE_MAX];
    uint8_t n = 0;
    int8_t  shift;
    uint8_t i;

    if (data == 0) return;
    if (len > 8u)  len = 8u;

    buf[n++] = 'T';
    for (shift = 28; shift >= 0; shift -= 4)
    {
        buf[n++] = s_hex[(id >> shift) & 0x0Fu];
    }
    buf[n++] = s_hex[len & 0x0Fu];
    for (i = 0; i < len; i++)
    {
        buf[n++] = s_hex[(data[i] >> 4) & 0x0Fu];
        buf[n++] = s_hex[data[i] & 0x0Fu];
    }
    buf[n++] = '\r';

    usart1_write(buf, n);
}

/* "0".."9"、"A".."F"、"a".."f" -> 0..15，其它字符 -> -1 */
static int8_t hexval(char c)
{
    if ((c >= '0') && (c <= '9')) return (int8_t)(c - '0');
    if ((c >= 'A') && (c <= 'F')) return (int8_t)(c - 'A' + 10);
    if ((c >= 'a') && (c <= 'f')) return (int8_t)(c - 'a' + 10);
    return -1;
}

/* 一条完整的主机命令。"\r" 是 SLCAN 对任何命令的成功应答；
   "T<8 hex><dlc><data>" 则还会把该帧发送出去。
*/
static void usart1_exec_line(void)
{
    uint8_t  i;
    int8_t   v, hi, lo;
    uint32_t id;
    uint8_t  dlc;
    uint8_t  data[8];

    /* '$' 开头的是文本命令（黑匣子等），交给注册的处理器，
       不走 SLCAN 的 '\r' 应答。                                   */
    if ((s_len > 0u) && (s_line[0] == '$'))
    {
        uint8_t i;

        for (i = 0u; i < USART1_CMD_HOOKS; i++)
        {
            if (s_cmd_hooks[i] != 0) s_cmd_hooks[i](s_line, s_len);
        }
        s_len = 0u;
        return;
    }

    usart1_write("\r", 1);        /* 成功应答，即使命令无法识别也回 */

    /* 先做形状检查："T" + 8 位 id + 1 位 dlc = 最少 10 个字符 */
    if ((s_len < 10u) || (s_line[0] != 'T'))
    {
        s_len = 0;
        return;
    }

    id = 0;
    for (i = 1; i <= 8u; i++)
    {
        v = hexval(s_line[i]);
        if (v < 0) { s_len = 0; return; }
        id = (id << 4) | (uint32_t)v;
    }

    dlc = (uint8_t)hexval(s_line[9]);
    if ((dlc > 8u) || (s_len != (uint8_t)(10u + 2u * dlc)))
    {
        s_len = 0;                /* 载荷长度不对：丢弃 */
        return;
    }

    for (i = 0; i < dlc; i++)
    {
        hi = hexval(s_line[10u + 2u * i]);
        lo = hexval(s_line[11u + 2u * i]);
        if ((hi < 0) || (lo < 0)) { s_len = 0; return; }
        data[i] = (uint8_t)((hi << 4) | lo);
    }

    (void)can1_send(id, data, dlc);

    /* 孤立节点永远收不到自己发出的帧（线上没有 ACK），所以没有第二个
       节点时，上面这次请求会在总线上消失，协议层根本看不到它。这里
       直接喂给 hook，就能只靠板子自己的 USB 线验证请求通路；总线上
       接了 CANable 时，请求会改从正常接收路径进来，行为没有任何变化。 */
    if (s_rx_hook != 0) s_rx_hook(id, data, dlc);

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
