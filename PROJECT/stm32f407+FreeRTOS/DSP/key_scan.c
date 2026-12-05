#include "key_scan.h"

/*
 * 非阻塞按键扫描 (状态机, 无 delay)
 *
 * 状态 0 IDLE      : 每 10~20ms 采样一次, 连续 2 次读到同一个键按下才认
 * 状态 1 WAIT_UP   : 等松手, 松手后回 IDLE, 保证"按一次只出一次事件"
 *
 *   S1 KEY0 - PA0     S2 KEY1 - PE2
 *   S3 KEY2 - PE3     S4 KEY3 - PE4
 * 按下为低电平, 内部上拉。
 */

static uint8_t s_state = 0;//上一次记录的按键状态
static uint8_t s_cnt   = 0;//按键 连续 计数
static uint8_t s_key   = 0;//按键值

static uint8_t key_read_raw(void) /* 读取原始键值 */
{
    if (GPIO_ReadInputDataBit(GPIOA, GPIO_Pin_0) == 0) return KEY_EVT_KEY0;
    if (GPIO_ReadInputDataBit(GPIOE, GPIO_Pin_2) == 0) return KEY_EVT_KEY1;
    if (GPIO_ReadInputDataBit(GPIOE, GPIO_Pin_3) == 0) return KEY_EVT_KEY2;
    if (GPIO_ReadInputDataBit(GPIOE, GPIO_Pin_4) == 0) return KEY_EVT_KEY3;
    return KEY_EVT_NONE;
}

//初始化按键
void key_scan_init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOA | RCC_AHB1Periph_GPIOE, ENABLE);

    GPIO_StructInit(&gpio);
    gpio.GPIO_Mode  = GPIO_Mode_IN;//输入模式
    gpio.GPIO_PuPd  = GPIO_PuPd_UP;//上拉
    gpio.GPIO_Speed = GPIO_Speed_25MHz;//低速

    gpio.GPIO_Pin = GPIO_Pin_0;
    GPIO_Init(GPIOA, &gpio);

    gpio.GPIO_Pin = GPIO_Pin_2 | GPIO_Pin_3 | GPIO_Pin_4;
    GPIO_Init(GPIOE, &gpio);

    s_state = 0;
    s_cnt   = 0;
    s_key   = 0;
}

uint8_t key_scan_poll(void)
{
    uint8_t raw = key_read_raw();//读取原始键值

    switch (s_state)
    {
    case 0:                                   /* 空闲,按键没按下: 等按下并消抖 */
        if (raw != KEY_EVT_NONE)//按键按下
        {
            if (s_cnt == 0)//第一次按下
            s_key = raw;//记录按键值
            if (raw == s_key && ++s_cnt >= 2)  /* 连续 2 次(约 20~40ms)或两次以上相同 */
            {
                s_cnt   = 0;//重置计数
                s_state = 1;                   /* 转去等松手 */
                return raw;                    /* 上报一次按键事件 */
            }
        }
        else
        {
            s_cnt = 0;
        }
        break;

    case 1:                                   /* 等松手 */
        if (raw == KEY_EVT_NONE)//上一次按下，这一次没按
        {
            s_cnt   = 0;
            s_state = 0;
        }
        break;

    default:
        s_state = 0;
        s_cnt   = 0;
        break;
    }
    return KEY_EVT_NONE;
}
