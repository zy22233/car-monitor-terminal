#ifndef __KEY_H
#define __KEY_H

#include "stm32f4xx.h"
#define KEY0        GPIO_ReadInputDataBit(GPIOA, GPIO_Pin_0)    /* 读取当前电平状态*/
#define KEY1        GPIO_ReadInputDataBit(GPIOE, GPIO_Pin_2)
#define KEY2        GPIO_ReadInputDataBit(GPIOE, GPIO_Pin_3)
#define KEY3        GPIO_ReadInputDataBit(GPIOE, GPIO_Pin_4)

#define KEY0_PRES    1              /* KEY0按下 */
#define KEY1_PRES    2              /* KEY1按下 */
#define KEY2_PRES    3              /* KEY2按下 */
#define KEY3_PRES    4              /* KEY3按下 */


uint8_t key_scan(uint8_t mode);

void Key_Init(void);

#endif 
