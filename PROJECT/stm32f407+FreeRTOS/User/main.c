#include "stm32f4xx.h"
#include "FreeRTOS.h"
#include "task.h"
#include "sys.h"
#include "led.h"
#include "delay.h"
#include "app_sensors.h"
#include "app_can.h"
#include "app_alarm.h"
#include "sysmon.h"
#include "beep.h"
#include "iic.h"
#include "app_cloud.h"
#include "app_blackbox.h"
#include "app_rs485.h"
#include "rs485_test.h"
#include "board_port.h"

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
    board_port_init();         /* 黄板：先让 FSMC 器件全部不选中，保护 CAN1(PD0/PD1) */
    delay_init(168);            /* DWT 微秒延时，软件 I2C 依赖它 */ 
    iic_init();                 /* 在任务启动之前创建 I2C 总线互斥锁：
                                   oled_ui 和传感器之后都会再调用
                                   iic_init()，如果那里发生竞争，
                                   会创建出两把不同的互斥锁 */
    beep_init();                /* 蜂鸣器初始化：上电先关掉，避免"嘀"一声 */
    app_alarm_init();           /* 告警状态初始化 */

    /* 指示任务放最低优先级：闪灯和蜂鸣器晚几十毫秒不影响功能，
       采集、CAN、显示优先。最初放在 3，复盘后改到 1。 */

    //创建任务并接受返回值 
    ret = xTaskCreate((TaskFunction_t)app_led_task,
                      (const char    *)"led",
                      (uint16_t       )256,
                      (void          *)NULL,
                      (UBaseType_t    )1,
                      (TaskHandle_t  *)&app_led_handle);
    configASSERT(ret == pdPASS);//如果创建失败，则断言失败

    app_sensors_start();        /* 传感器：MPU6050 + 电位器 -> UI 快照      */
    app_can_start();            /* CAN1 250k：回环自测 + 接收任务            */
    app_cloud_start();          /* G7：ESP8266 + MQTT 连接巴法云            */
    app_blackbox_start();       /* W25Q128 事件记录（黑匣子）                */
    app_rs485_start();          /* Modbus 主站：200 ms 写副板、读诊断        */
    sysmon_start();             /* 看门狗 + 心跳，最后启动                   */

    vTaskStartScheduler();//打开调度器

    for (;;)
    {
    }
}

 /* 短鸣两声：每声 40 ms，间隔 40 ms，总共约 120 ms。*/
static void beep_alarm_twice(void)
{
    beep_on();
    vTaskDelay(pdMS_TO_TICKS(40));
    beep_off();
    vTaskDelay(pdMS_TO_TICKS(40));
    beep_on();
    vTaskDelay(pdMS_TO_TICKS(40));
    beep_off();
}

/* LED 指示
 *   正常  -> PF9 每 500 ms 翻转一次（约 1 Hz 心跳）
 *   有告警 -> PF9 每 100 ms 翻转一次（约 5 Hz 快闪）
 *
 * 蜂鸣器 PF8：告警刚出现时短鸣两声（40 ms + 40 ms），
 * 持续告警不重复响；有源蜂鸣器只能靠缩短时间降低打扰。
 */
static void app_led_task(void *pvParameters)
{
    uint8_t alarm_active;
    uint8_t was_active = 0;

    (void)pvParameters;

    for (;;)
    {
        alarm_active = app_alarm_active();//获取告警状态

        /* 告警刚出现时短鸣两声；持续告警不重复响 */
        if ((alarm_active != 0u) && (was_active == 0u))//如果不是没报警状态
        {
            beep_alarm_twice();//短鸣两声
        }
        was_active = alarm_active;//记录当前告警状态

        PFout(9) = ~PFout(9);
        vTaskDelay(pdMS_TO_TICKS(alarm_active ? 100 : 500));//如果是报警则快闪
    }
}
