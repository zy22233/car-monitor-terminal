#ifndef __APP_BLACKBOX_H
#define __APP_BLACKBOX_H

#include <stdint.h>

/* 黑匣子：板载 W25Q128（16 MB）事件记录
 *
 * 记录三类事件：
 *   1. 上电/复位（含复位原因、故障任务）
 *   2. 告警等级变化（等级、位图、车速/水温/侧倾/俯仰）
 *   3. 阈值变更（来源 CAN / 云端，以及变更后的四个值）
 *
 * 存储：4 KB 扇区环形，每扇区 127 条 32 字节记录，扇区头在写满时落盘。
 * 掉电写坏的记录由 magic + CRC 丢弃；满了覆盖最旧扇区。
 */

#define BB_EVT_BOOT        1u
#define BB_EVT_ALARM       2u
#define BB_EVT_THRESHOLD   3u

#define BB_SRC_NONE        0u
#define BB_SRC_CAN         1u
#define BB_SRC_CLOUD       2u

/* main() 里、调度器启动前调用：创建黑匣子任务并注册 $BB 命令 */
void app_blackbox_start(void);

/* sensor 任务：告警等级变化时调用 */
void app_blackbox_log_alarm(uint8_t level, uint16_t bits,
                            int16_t speed_kmh, int16_t coolant_c,
                            int16_t roll_d10, int16_t pitch_d10);

/* CAN / 云端：阈值命令生效后调用，source = BB_SRC_CAN / BB_SRC_CLOUD */
void app_blackbox_log_threshold(uint8_t source);

/* 请求导出最近 n 条到 USART1；实际打印在黑匣子任务里完成 */
void app_blackbox_dump(uint16_t n);

#endif
