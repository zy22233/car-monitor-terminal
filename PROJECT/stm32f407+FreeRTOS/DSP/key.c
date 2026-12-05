#include "key.h"
#include "delay.h"
/*
S1  KEY0   ---PA0
S2  KEY1   ---PE2
S3  KEY2   ---PE3
S4  KEY3   ---PE4

没有按下时是 高电平  按下是低电平
输入模式   上拉  速度  
*/
void Key_Init(void)
{
	GPIO_InitTypeDef GPIO_InitStruct;
	
	//时钟使能
	RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOA, ENABLE);
	RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOE, ENABLE);
	
	//GPIO初始化
	GPIO_InitStruct.GPIO_Pin = GPIO_Pin_0; //引脚
	GPIO_InitStruct.GPIO_Mode = GPIO_Mode_IN ;//输入模式
	GPIO_InitStruct.GPIO_PuPd = GPIO_PuPd_UP ;//上拉
	GPIO_InitStruct.GPIO_Speed = GPIO_Speed_25MHz;//速度
	GPIO_Init(GPIOA, &GPIO_InitStruct);

	//GPIO初始化
	GPIO_InitStruct.GPIO_Pin = GPIO_Pin_2 | GPIO_Pin_3|GPIO_Pin_4; //引脚
	GPIO_InitStruct.GPIO_Mode = GPIO_Mode_IN ;//
	GPIO_InitStruct.GPIO_PuPd = GPIO_PuPd_UP ;//上拉
	GPIO_InitStruct.GPIO_Speed = GPIO_Speed_25MHz;//速度
	GPIO_Init(GPIOE, &GPIO_InitStruct);
}


/**
 * @brief       按键扫描函数
 * @param       mode:0 / 1, 具体含义如下:
 *   @arg       0,  不支持连续按(当按键按下不放时, 只有第一次调用会返回键值,
 *                  必须松开以后, 再次按下才会返回其他键值)
 *   @arg       1,  支持连续按(当按键按下不放时, 每次调用该函数都会返回键值)
 * @retval      键值, 定义如下:
 *              KEY0_PRES, 1, KEY0按下
 *              KEY1_PRES, 2, KEY1按下
 *              KEY2_PRES, 3, KEY2按下
 *              KEY3_PRES, 4, KEY3按下
 */
uint8_t key_scan(uint8_t mode)
{
    static uint8_t key_up = 1;  /* 按键按松开标志 */
    uint8_t keyval = 0;//按键值

    if (mode) key_up = 1;       /* 支持连按 */

    if (key_up && (KEY0 == 0 || KEY1 == 0 || KEY2 == 0 || KEY3 == 0))  /* 按键松开标志为1, 且有任意一个按键按下了 */
    {
        delay_ms(10);           /* 去抖动 */
        key_up = 0;

        //判断是哪个按键按下 并返回对应的值
        if (KEY0 == 0)  keyval = KEY0_PRES;

        if (KEY1 == 0)  keyval = KEY1_PRES;

        if (KEY2 == 0)  keyval = KEY2_PRES;

        if (KEY3 == 0)  keyval = KEY3_PRES;
    }
    else if (KEY0 == 1 && KEY1 == 1 && KEY2 == 1 && KEY3 == 1) /* 没有任何按键按下, 标记按键松开 */
    {
        key_up = 1;
    }

    return keyval;              /* 返回键值 */
}

