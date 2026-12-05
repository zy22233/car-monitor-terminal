#ifndef __OLED_UI_H
#define __OLED_UI_H

#include "stm32f4xx.h"

/* 1 = 中文标签（源文件用 UTF-8 转义 + 字库），0 = 英文缩写（纯 ASCII，不依赖字库） */
#define OLED_UI_USE_CN        1

/* 调试模式：1 = 系统页第 4 行显示 CAN 诊断码，0 = 正常显示 */
#define UI_DEBUG_RAW          0

/* 踏板标定：1 = 环境页第 4 行显示 PF6 原始 ADC / 百分比；
   标定完改回 0，恢复正常显示车速 */
#define UI_DEBUG_PEDAL        0

/* 显示页面 */
#define UI_PAGE_VEHICLE       0
#define UI_PAGE_ENV           1
#define UI_PAGE_SYS           2
#define UI_PAGE_ALARM         3
#define UI_PAGE_NUM           3      /* 前 3 页可以按键循环，告警页自动弹出 */

/* 显示数据快照：只读结构，避免任务里频繁 printf 格式化 */
typedef struct
{
    int16_t  speed_kmh;      /* 车速 km/h */
    uint8_t  throttle_pct;   /* 踏板 % (0~100) */
    int16_t  roll_d10;       /* 侧倾 x0.1 度 */
    int16_t  pitch_d10;      /* 俯仰 x0.1 度 */
    int16_t  temp_d10;       /* 环境温度 x0.1 度 */
    uint8_t  humi_pct;       /* 湿度 % */
    uint8_t  env_ok;         /* 1 = 温湿度有效，0 显示 -- */
    uint16_t adc_mv;         /* 电位器电压 mV */
    uint16_t th_raw;         /* 踏板原始 ADC 0~4095 */
    uint8_t  can_diag;       /* CAN 自检诊断码 */
    uint16_t can_tx;         /* CAN 发送计数 */
    uint16_t can_rx;         /* CAN 接收计数 */
    uint8_t  can_online;     /* 1 = CAN 在线 */
    uint8_t  sys_ok;         /* 1 = 关键自检通过 */
    uint8_t  wifi_online;    /* 1 = WiFi/MQTT 在线 */
    uint8_t  net_state;      /* 0=off 1=connecting 2=online */
    uint8_t  net_err;        /* 0 none 1=AT 2=WiFi 3=TCP 4=MQTT */
    uint32_t uptime_s;       /* 运行时间 */
    uint8_t  alarm_level;    /* 0 正常, 1 注意, 2 警告 */
    const char *alarm_text;  /* 告警文字，指向字库中的字符串 */
    uint8_t     reset_cause; /* sysmon_reset_t: 0 上电 1 软件 2 看门狗 3 栈溢出 */
    const char *reset_task;  /* 栈溢出时的任务名 (ASCII)，否则 NULL */
} oled_ui_data_t;

/* 传感器任务调用：更新显示数据（内部进临界区，可跨任务调用） */
void oled_ui_set_data(const oled_ui_data_t *data);

/* 创建显示任务（内部完成 oled_init + 按键扫描 + 刷新） */
void oled_ui_start(void);

#endif
