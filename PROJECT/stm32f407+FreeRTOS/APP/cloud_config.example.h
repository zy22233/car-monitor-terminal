#ifndef __CLOUD_CONFIG_H
#define __CLOUD_CONFIG_H

/* ==========================================================================
 * 云端配置模板
 *
 * 用法：把本文件复制为同目录下的 cloud_config.h，填入下面 4 个值后再编译。
 *       cloud_config.h 含个人凭据，已被 .gitignore 忽略，不会进入仓库。
 *
 * 1. WiFi：2.4G 热点名称和密码（ESP8266 只支持 2.4G）。
 * 2. 巴法云私钥：登录 bemfa.com -> 控制台 -> 获取私钥（32 位）。
 * 3. 主题名：控制台 -> MQTT 设备云 -> 新建两个主题（字母/数字），
 *    例如 car1（遥测）和 car1cmd（下行命令）。
 *    订阅端订阅 car1 收遥测；下发阈值发布到 car1cmd。
 *
 * 留空 = 未配置：固件不会尝试联网，只做模块 AT 检测，不影响其它功能。
 * 详细步骤见 docs/上云联调.md。
 * ========================================================================== */

#define CFG_WIFI_SSID     ""          /* TODO: 2.4G WiFi 名称 */
#define CFG_WIFI_PASS     ""          /* TODO: WiFi 密码      */
#define CFG_BEMFA_UID     ""          /* TODO: 巴法云私钥     */
#define CFG_BEMFA_TOPIC   "car1"      /* TODO: MQTT 主题名    */
#define CFG_BEMFA_CMD_TOPIC "car1cmd" /* 独立下行命令主题    */

/* ==================== 服务器参数（一般不用改） ==================== */
#define CFG_BEMFA_HOST    "bemfa.com" /* 巴法云 MQTT 服务器   */
#define CFG_BEMFA_PORT    9501u       /* 明文 MQTT 端口       */

#define CFG_PUB_PERIOD_MS 1000u       /* 遥测上报周期         */
#define CFG_PING_PERIOD_S 25u         /* MQTT 心跳（keepalive 60s） */

#endif
