#ifndef __J1939_H
#define __J1939_H

#include "stm32f4xx.h"

/* J1939 应用层，协议约定见 docs/J1939-PGN contract v1.0 */

#define J1939_SA                0x80u

#define J1939_PGN_ET1           65262UL   /* 0xFEEE 发动机温度 1           */
#define J1939_PGN_VS            65265UL   /* 0xFEF1 车速                  */
#define J1939_PGN_AMB           65269UL   /* 0xFEF5 环境参数               */
#define J1939_PGN_PROPB         65280UL   /* 0xFF00 专有 B：姿态          */
#define J1939_PGN_CMD           65281UL   /* 0xFF01 阈值命令               */
#define J1939_PGN_REQUEST       59904UL   /* 0xEA00 请求                   */

/* 65281 命令的第 5 个字节；只有该值存在时终端才修改阈值，
   这样随便一帧数据不会误改                                              */
#define J1939_CMD_MAGIC         0xA5u

#define J1939_PRIO_VS           3u
#define J1939_PRIO_DEFAULT      6u

/* 应用层交过来的快照 */
typedef struct
{
    uint16_t speed_x256;      /* 单位 1/256 km/h                  */
    uint8_t  pedal_pct;       /* 0..100 %，0xFF = 不可用           */
    int16_t  coolant_c;       /* 摄氏度，已由应用层加好偏移        */
    int16_t  ambient_c;       /* 摄氏度                            */
    uint8_t  humidity_pct;    /* 0..100 %                          */
    int16_t  roll_d10;        /* 0.1 度                            */
    int16_t  pitch_d10;       /* 0.1 度                            */
    int16_t  yaw_d10;         /* 0.1 度/s                          */
    uint8_t  alarm_level;     /* 0..3                             */
    uint8_t  status_bits;     /* 见协议，0xFF00 的第 8 字节        */
    uint8_t  valid;           /* 1 = 首次采集已完成                */
    uint8_t  env_ok;          /* 1 = DHT11 读数有效                */
} j1939_input_t;

/* 构造 29 位标识符：prio(3) | PF(8) | PS(8) | SA(8) */
uint32_t j1939_make_id(uint8_t prio, uint32_t pgn, uint8_t sa);

/* 周期更新快照，任意任务调用都安全 */
void j1939_set_input(const j1939_input_t *in);
void j1939_get_input(j1939_input_t *out);   /* 线程安全地读取快照 */

/* 立刻用最新快照发送一个 PGN；返回 1 = 已入队 */
uint8_t j1939_send_pgn(uint32_t pgn);

/* 在 CAN 接收任务里对每一帧调用 */
void j1939_on_rx(uint32_t id, const uint8_t *data, uint8_t len);

/* 创建 20 ms 广播调度任务 */
void j1939_start(void);

/* 自启动以来已发送的帧数 */
uint16_t j1939_tx_count(void);

#endif
