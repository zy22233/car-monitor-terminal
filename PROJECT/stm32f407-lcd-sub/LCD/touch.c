#include "touch.h"
#include "sys.h"
#include "delay.h"

/* 电阻屏芯片连接引脚（与黄色板丝印/原理图的 T_xxx 网络一一对应） */
#define PEN     PBin(1)      /* T_PEN  ：按下为低 */
#define DOUT    PBin(2)      /* T_MISO */
#define TDIN    PFout(11)    /* T_MOSI */
#define TCLK    PBout(0)     /* T_SCK  */
#define TCS     PCout(13)    /* T_CS   */

/* XPT2046 的命令字：1 A2A1A0 1 0 PD1PD0
   12 位、差分模式、按下中断使能。低 4 位 = 0x0 时 PENIRQ 有效。      */
#define CMD_RD_X    0xD0u     /* 读轴 X */
#define CMD_RD_Y    0x90u     /* 读轴 Y */

#define TP_READ_TIMES   5u    /* 每个坐标读几次再滤波 */
#define TP_LOST_VAL     1u    /* 排序后去掉最大最小的个数 */

void touch_init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOB | RCC_AHB1Periph_GPIOC |
                           RCC_AHB1Periph_GPIOF, ENABLE);

    /* PB1 / PB2：输入，上拉（没按下时 PEN 是高电平） */
    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin   = GPIO_Pin_1 | GPIO_Pin_2;
    gpio.GPIO_Mode  = GPIO_Mode_IN;
    gpio.GPIO_PuPd  = GPIO_PuPd_UP;
    GPIO_Init(GPIOB, &gpio);

    /* PB0：时钟，输出 */
    TCLK = 0;
    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin   = GPIO_Pin_0;
    gpio.GPIO_Mode  = GPIO_Mode_OUT;
    gpio.GPIO_OType = GPIO_OType_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOB, &gpio);

    /* PF11：数据，输出 */
    TDIN = 0;
    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin   = GPIO_Pin_11;
    gpio.GPIO_Mode  = GPIO_Mode_OUT;
    gpio.GPIO_OType = GPIO_OType_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOF, &gpio);

    /* PC13：片选，输出。这个脚由备用电池域供电，带载能力弱，
       速度只能设到 2 MHz。                                             */
    TCS = 1;
    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin   = GPIO_Pin_13;
    gpio.GPIO_Mode  = GPIO_Mode_OUT;
    gpio.GPIO_OType = GPIO_OType_PP;
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    GPIO_Init(GPIOC, &gpio);
}

/* 模拟 SPI 写一个字节：高位先出，时钟上升沿有效 */
static void tp_write_byte(uint8_t num)
{
    uint8_t count;

    for (count = 0; count < 8u; count++)
    {
        if ((num & 0x80u) != 0u) TDIN = 1;
        else                     TDIN = 0;
        num <<= 1;
        TCLK = 0;
        delay_us(1);
        TCLK = 1;
    }
}

/* 读一次 A/D：发命令字，等转换，再读 16 位（高 12 位有效） */
static uint16_t tp_read_ad(uint8_t cmd)
{
    uint8_t  count;
    uint16_t num = 0;

    TCLK = 0;              /* 先拉低时钟   */
    TDIN = 0;              /* 拉低数据线   */
    TCS  = 0;              /* 选中触摸 IC  */
    tp_write_byte(cmd);
    delay_us(6);           /* 转换时间最长 6 us */
    TCLK = 0;
    delay_us(1);
    TCLK = 1;              /* 给一个时钟，清掉 BUSY */
    delay_us(1);
    TCLK = 0;
    /* 时序和标准 SPI 方式 0 一致：数据在下降沿更新，等稳定后在上升沿读走。
       16 拍依次是 D11~D0 和补的 4 个 0，所以最后右移 4 位。            */
    for (count = 0; count < 16u; count++)
    {
        num <<= 1;
        TCLK = 0;
        delay_us(1);
        TCLK = 1;
        if (DOUT != 0) num++;
    }
    num >>= 4;             /* 只有高 12 位有效 */
    TCS = 1;               /* 释放片选 */
    return num;
}

/* 读一个轴：读 TP_READ_TIMES 次，排序后去掉最大最小，剩下的取平均 */
static uint16_t tp_read_filtered(uint8_t cmd)
{
    uint16_t buf[TP_READ_TIMES];
    uint16_t sum = 0;
    uint16_t temp;
    uint16_t i, j;

    for (i = 0; i < TP_READ_TIMES; i++) buf[i] = tp_read_ad(cmd);

    for (i = 0; i < (uint16_t)(TP_READ_TIMES - 1u); i++)      /* 冒泡排序 */
    {
        for (j = (uint16_t)(i + 1u); j < TP_READ_TIMES; j++)
        {
            if (buf[i] > buf[j])
            {
                temp    = buf[i];
                buf[i]  = buf[j];
                buf[j]  = temp;
            }
        }
    }

    for (i = TP_LOST_VAL; i < (uint16_t)(TP_READ_TIMES - TP_LOST_VAL); i++)
    {
        sum = (uint16_t)(sum + buf[i]);
    }
    return (uint16_t)(sum / (TP_READ_TIMES - 2u * TP_LOST_VAL));
}

uint8_t touch_pressed(void)
{
    return (PEN == 0) ? 1u : 0u;
}

uint8_t touch_read(uint16_t *x, uint16_t *y)
{
    uint16_t x1, y1, x2, y2;

    if (PEN != 0) return 0u;                    /* 没有按下 */

    x1 = tp_read_filtered(CMD_RD_X);
    y1 = tp_read_filtered(CMD_RD_Y);
    x2 = tp_read_filtered(CMD_RD_X);
    y2 = tp_read_filtered(CMD_RD_Y);

    /* 贴边、刚落下或抬起时，两次读数可能差得比较多。以前这里整帧丢掉，
       结果屏左右两边一整片都判不出滑动，只有中间读数稳的地方好使。
       现在不再丢：取两次读数的平均交给上层，真正的乱跳由 ui_gesture 的
       “跳变只丢一步”过滤。                                                */
    *x = (uint16_t)((x1 + x2) / 2u);
    *y = (uint16_t)((y1 + y2) / 2u);
    return 1u;
}
