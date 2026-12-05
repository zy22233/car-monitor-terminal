#include "beep.h"

//BUZZER1--->BEEP--->PF8  高电平响

void beep_init(void)
{
	GPIO_InitTypeDef GPIO_InitStructure;
	//端口时钟使能
	RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOF, ENABLE);
	
	//GPIO引脚初始化
	GPIO_InitStructure.GPIO_Mode=GPIO_Mode_OUT;//输出
	GPIO_InitStructure.GPIO_Pin=GPIO_Pin_8;//8号引脚
	GPIO_InitStructure.GPIO_OType=GPIO_OType_PP;//推挽
	GPIO_InitStructure.GPIO_PuPd=GPIO_PuPd_UP;//上拉
	GPIO_InitStructure.GPIO_Speed=GPIO_Speed_100MHz;//高速
	GPIO_Init(GPIOF, &GPIO_InitStructure);

	/* 上电先关掉，避免一通电就"嘀"一声 */
	GPIO_ResetBits(GPIOF, GPIO_Pin_8);
}

/* 响：PF8 输出高电平 */
void beep_on(void)
{
	GPIO_SetBits(GPIOF, GPIO_Pin_8);
}

/* 停：PF8 输出低电平 */
void beep_off(void)
{
	GPIO_ResetBits(GPIOF, GPIO_Pin_8);
}
