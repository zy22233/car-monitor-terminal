#ifndef __APP_CLOUD_H
#define __APP_CLOUD_H

#include <stdint.h>

/* G7 上云：ESP8266 + MQTT -> 巴法云
 *
 * 数据流：sensor 快照 -> JSON -> MQTT PUBLISH（QoS0）-> bemfa 主题/set
 * 上报周期 1 s，心跳 25 s（巴法云 60 s 无数据会断链）。
 *
 * 状态机：PROBE(AT) -> WIFI(CWJAP) -> TCP(CIPSTART) -> MQTT(CONNECT)
 *         -> RUN(周期发布) ；任何一步失败按梯度回退重连。
 * 未填 cloud_config.h 时只做模块检测，不联网，不影响系统其他部分。
 */

void    app_cloud_start(void);    /* main() 里、调度器启动前调用 */
uint8_t app_cloud_ok(void);       /* 1 = MQTT 已连接，在正常上报 */
uint8_t app_cloud_state(void);    /* 0=未配置/等模块 1=连接中 2=在线 */
uint8_t app_cloud_err(void);      /* 0 无 1 无AT 2 WiFi 3 TCP 4 MQTT */

#endif
