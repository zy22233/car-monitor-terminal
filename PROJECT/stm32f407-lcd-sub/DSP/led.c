#include "led.h"

//D9--->LED0--->PF9  低电平亮

void led_init(void)
{
	GPIO_InitTypeDef GPIO_InitStructure;
	//端口时钟使能
	RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOF, ENABLE);
	
	//GPIO引脚初始化
	GPIO_InitStructure.GPIO_Mode=GPIO_Mode_OUT;//输出
	GPIO_InitStructure.GPIO_Pin=GPIO_Pin_9|GPIO_Pin_10;//9号引脚
	GPIO_InitStructure.GPIO_OType=GPIO_OType_PP;//推挽
	GPIO_InitStructure.GPIO_PuPd=GPIO_PuPd_UP;//上拉
	GPIO_InitStructure.GPIO_Speed=GPIO_Speed_100MHz;//高速
	GPIO_Init(GPIOF, &GPIO_InitStructure);//PF9引脚初始化
}
