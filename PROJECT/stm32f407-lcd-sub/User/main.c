#include "stm32f4xx.h"
#include "FreeRTOS.h"
#include "task.h"
#include "sys.h"
#include "led.h"
#include "delay.h"
#include "app_ui.h"
#include "app_rs485.h"
#include "sysmon.h"
#include "rs485_test.h"

static TaskHandle_t app_led_handle = NULL;//任务句柄
static void app_led_task(void *pvParameters);

/* 硬件故障：LED 快速闪烁，不用调试器也能看到 */
void HardFault_Handler(void)//报错处理任务
{
    volatile uint32_t i;
    for (;;)//死循环
    {
        PFout(9) = 0;//设置为低电平
        for (i = 0; i < 800000u; i++) { }
        PFout(9) = 1;
        for (i = 0; i < 800000u; i++) { }
    }
}

int main(void)
{
    BaseType_t ret;//任务发送的返回值

#if RS485_TEST_MODE
    rs485_test_run();          /* 只跑 RS485 收发测试，不返回；测完把
                                  APP/rs485_test.h 里的 RS485_TEST_MODE 改回 0 */
#endif

    led_init();
    delay_init(168);            /* DWT 微秒延时，触摸读取依赖它 */

    /* 指示任务放最低优先级：闪灯晚几十毫秒不影响功能 */

    //创建任务并接受返回值
    ret = xTaskCreate((TaskFunction_t)app_led_task,
                      (const char    *)"led",
                      (uint16_t       )256,
                      (void          *)NULL,
                      (UBaseType_t    )1,
                      (TaskHandle_t  *)&app_led_handle);
    configASSERT(ret == pdPASS);//如果创建失败，则断言失败

    app_rs485_start();          /* RS485 从站 + 调试串口                  */
    app_ui_start();             /* 显示：LCD 初始化 + 触摸扫描 + 刷新      */
    sysmon_start();             /* 看门狗 + 心跳，最后启动                 */

    vTaskStartScheduler();//打开调度器

    for (;;)
    {
    }
}

/* LED 指示（PF9）
 *   正常      -> 每 500 ms 翻转一次（约 1 Hz 心跳）
 *   有告警    -> 每 100 ms 翻转一次（约 5 Hz 快闪）
 * 告警等级来自主板写进来的寄存器；主板离线时按"正常"闪。
 */
static void app_led_task(void *pvParameters)
{
    (void)pvParameters;

    for (;;)
    {
        PFout(9) = ~PFout(9);
        vTaskDelay(pdMS_TO_TICKS((app_ui_alarm_level() != 0u) ? 100u : 500u));
    }
}
