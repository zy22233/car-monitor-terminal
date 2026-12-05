#include "app_can.h"
#include "can1.h"
#include "sysmon.h"
#include "usart1.h"
#include "j1939.h"
#include "FreeRTOS.h"
#include "task.h"

static uint8_t s_ok = 0;

uint8_t app_can_ok(void)
{
    return s_ok;
}

uint8_t app_can_diag(void)
{
    return can1_diag();
}

void app_can_counts(uint16_t *tx, uint16_t *rx)
{
    can1_counts(tx, rx);
}

/* 清空接收 FIFO，把每一帧都交给 J1939 协议层 */
static void can_task(void *param)
{
    uint32_t id;
    uint8_t  d[8], n;
    (void)param;

    for (;;)
    {
        sysmon_heartbeat(SYSMON_TASK_CAN);

        while (can1_receive(&id, d, &n))
        {
            j1939_on_rx(id, d, n);
        }
        usart1_poll();              /* 在调试链路上应答 SLCAN 握手 */


        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void app_can_start(void)
{
    usart1_init();                 /* 调试镜像串口，115200 8N1 */
    usart1_set_rx_hook(j1939_on_rx);   /* PC 发来的请求直接进入协议层 */

    s_ok = can1_selftest();        /* 回环自检，不需要外部节点 */
    can1_init(CAN1_MODE_NORMAL);

    xTaskCreate((TaskFunction_t)can_task, "can", 256, NULL, 2, NULL);

    j1939_start();                 /* 20 ms 周期广播调度器 */
}
