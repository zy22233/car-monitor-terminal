#ifndef __SYSMON_H
#define __SYSMON_H

#include <stdint.h>

/* 系统监控：心跳 + 独立看门狗 + 故障钩子。
 *
 * 每个关键任务每圈调用一次 sysmon_heartbeat() 报到；
 * 最低优先级的监控任务每 500 ms 检查一次——
 *   全部都报到过  -> 喂狗
 *   有谁没报到    -> 记日志、故意不喂狗，2 s 后 IWDG 复位
 * 监控任务自己卡死也一样：没人喂狗，照样复位。
 */

 //下标宏
#define SYSMON_TASK_SENSOR  0u
#define SYSMON_TASK_J1939   1u
#define SYSMON_TASK_CAN     2u
#define SYSMON_TASK_OLED    3u   /* 显示任务已删除（显示在副板 LCD）。槽位保留：
                                    J1939 65280 B6[7:4] 的故障任务索引 3 仍是它，
                                    监控循环已跳过该槽，不会误判饿死。 */
#define SYSMON_TASK_CLOUD   4u
#define SYSMON_TASK_NUM     5u

typedef enum
{
    SYSMON_RST_POWER = 0,    /* 上电（POR 或按键 NRST）          */
    SYSMON_RST_SOFT,         /* 软件复位                          */
    SYSMON_RST_WDT,          /* 看门狗复位                        */
    SYSMON_RST_STACK         /* 栈溢出/内存钩子后复位             */
} sysmon_reset_t;

void sysmon_heartbeat(uint8_t id);
void sysmon_start(void);                 /* main() 里、调度器启动前调用 */

sysmon_reset_t sysmon_reset_cause(void);
const char   *sysmon_reset_task(void);   /* 栈溢出的任务名，可能为 NULL  */
uint8_t       sysmon_fault_task(void);  /* 0xFF = 未知，其他为 SYSMON_TASK_xxx */
uint8_t       sysmon_diag_byte(void);   /* bit7 = 监控进入过，bit6..0 = 喂狗次数 */
uint8_t       sysmon_fault_code(void);  /* 0xFF = 无，否则为 applog 错误码 >> 8 */
const char   *sysmon_task_name(uint8_t id);

/* 调试面包屑：传感器任务在即将进入某个阶段时打上标记，
   这样从总线上（65265 B3）就能定位卡住的循环。                       */
void          sysmon_set_stage(uint8_t stage);
uint8_t       sysmon_stage(void);

/* 原始心跳计数，用于从总线侧调试任务是否还活着 */
uint32_t      sysmon_beats(uint8_t id);

/* 由 FreeRTOS 钩子调用：记日志、把任务名写进备份寄存器（复位不丢），
   然后原地打转不再喂狗，让 IWDG 完成复位                            */
void sysmon_fault(uint16_t code, const char *task_name);

#endif
