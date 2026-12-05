#include "app_alarm.h"

/* 本文件只做告警判断，不碰 GPIO、不调用延时函数。
 * 这样可以在电脑上单独编译运行测试（tests/test_alarm.c）。
 */

/* ------------------------------------------------------------
 * 中文文字统一写成 UTF-8 的十六进制转义（\xNN），
 * 因为源文件是 GBK，直接写中文会被 ARMCC 按 GBK 解释，
 * 而 OLED 字库是按 UTF-8 排的。转义写法与文件编码无关。
 * 这些文字直接显示在 OLED 告警页上，长度尽量短。
 * ------------------------------------------------------------ */
#define TXT_NONE      "\xE6\xAD\xA3\xE5\xB8\xB8"                          /* 正常     */
#define TXT_SPEED     "\xE8\xB6\x85\xE9\x80\x9F"                          /* 超速     */
#define TXT_SPEED_W   "\xE8\xB6\x85\xE9\x80\x9F\xE6\x8A\xA5\xE8\xAD\xA6"  /* 超速报警 */
#define TXT_COOLANT   "\xE6\xB0\xB4\xE6\xB8\xA9\xE8\xB6\x85\xE9\x99\x90"  /* 水温超限 */
#define TXT_ROLL      "\xE4\xBE\xA7\xE5\x80\xBE\xE8\xB6\x85\xE9\x99\x90"  /* 侧倾超限 */
#define TXT_IMU       "\xE5\xA7\xBF\xE6\x80\x81\xE6\x95\x85\xE9\x9A\x9C"  /* 姿态故障 */
#define TXT_ENV       "\xE6\xB9\xBF\xE5\xBA\xA6\xE6\x95\x85\xE9\x9A\x9C"  /* 湿度故障 */
/* 每条规则记住自己的状态，用来实现"回差"（防止在阈值附近抖动） */
static uint8_t s_speed_state;    /* 车速：0 正常 / 1 提示 / 2 报警 */
static uint8_t s_coolant_on;     /* 水温：1 = 正在报警 */
static uint8_t s_roll_on;        /* 侧倾：1 = 正在报警 */
/* 对外输出的结果 */
static uint8_t     s_level = ALARM_NONE;
static const char *s_text  = TXT_NONE;
static uint16_t    s_bits;

/* 运行期阈值（G8）。由云端任务写入、传感器任务读取。Cortex-M4 上
   16 位对齐的读写是原子操作，所以只用 volatile 就够了。            */
static volatile int16_t s_spd_notice  = ALARM_SPEED_NOTICE_KMH;
static volatile int16_t s_spd_warn    = ALARM_SPEED_WARN_KMH;
static volatile int16_t s_clt_notice  = ALARM_COOLANT_NOTICE_C;
static volatile int16_t s_roll_notice = ALARM_ROLL_NOTICE_D10;

/* 回差宽度：清除阈值 = 触发阈值 - 回差 */
#define ALARM_SPD_HYST_KMH   5
#define ALARM_CLT_HYST_C     5
#define ALARM_ROLL_HYST_D10  50
/* 上电时先把状态清零，避免带着旧值启动 */
void app_alarm_init(void)
{
    s_speed_state = 0;
    s_coolant_on  = 0;
    s_roll_on     = 0;
    s_level       = ALARM_NONE;
    s_text        = TXT_NONE;
    s_bits        = 0;
}
/* 每 20 ms 由 app_sensors 调用一次，做一次完整判断 */
void app_alarm_update(const app_alarm_input_t *in)
{
    uint8_t     level;
    const char *text;
    uint16_t    bits;

    if (in == 0)
    {
        return;
    }
    /* 先假设正常，每条规则再按自己的条件去"升级" */
    level = ALARM_NONE;
    text  = TXT_NONE;
    bits  = 0;
    /* ================= 规则 1：超速 =================
     * 110 km/h 以上 -> 2 级报警
     *  90 km/h 以上 -> 1 级提示
     *  85 km/h 以下 -> 清除（90 到 85 之间是回差）
     */
    if (in->speed_kmh >= s_spd_warn)
    {
        s_speed_state = 2;
    }
    else if (in->speed_kmh >= s_spd_notice)
    {
        s_speed_state = 1;
    }
    else if (in->speed_kmh <= (int16_t)(s_spd_notice - ALARM_SPD_HYST_KMH))
    {
        s_speed_state = 0;
    }

    if (s_speed_state == 2)
    {
        bits |= ALARM_BIT_SPEED;
        level = ALARM_WARN;
        text  = TXT_SPEED_W;
    }
    else if (s_speed_state == 1)
    {
        bits |= ALARM_BIT_SPEED;
        level = ALARM_NOTICE;
        text  = TXT_SPEED;
    }
    /* ================= 规则 2：水温 =================
     * 板上没有水温传感器，65262 发的是"环境温度 + 40"的模拟值。
     * 环境温度很难超过 55 度，所以这条规则主要用于演示；
     * 阈值和真实车的冷却液报警逻辑保持一致。
     */
    if (in->coolant_c >= s_clt_notice)
    {
        s_coolant_on = 1;
    }
    else if (in->coolant_c <= (int16_t)(s_clt_notice - ALARM_CLT_HYST_C))
    {
        s_coolant_on = 0;
    }

    if (s_coolant_on == 1)
    {
        if (level < ALARM_NOTICE)        /* 不要覆盖更高级别的告警 */
        {
            level = ALARM_NOTICE;
            text  = TXT_COOLANT;
        }
    }
    /* ================= 规则 3：侧倾 =================
     * 超过 30 度报警，回落到 25 度以内才清除。
     */
    if ((in->roll_d10 >= s_roll_notice) ||
        (in->roll_d10 <= -s_roll_notice))
    {
        s_roll_on = 1;
    }
    else if ((in->roll_d10 <= (int16_t)(s_roll_notice - ALARM_ROLL_HYST_D10)) &&
             (in->roll_d10 >= (int16_t)(ALARM_ROLL_HYST_D10 - s_roll_notice)))
    {
        s_roll_on = 0;
    }

    if (s_roll_on == 1)
    {
        bits |= ALARM_BIT_ROLL;
        if (level < ALARM_NOTICE)
        {
            level = ALARM_NOTICE;
            text  = TXT_ROLL;
        }
    }
    /* ================= 规则 4：传感器掉线 =================
     * 传感器掉线比"数据超标"更严重，所以放在最后判断；
     * IMU 掉线直接定 2 级，温湿度掉线定 1 级。
     */
    if (in->mpu_ok == 0)
    {
        bits |= ALARM_BIT_IMU;
        level = ALARM_WARN;
        text  = TXT_IMU;
    }
    else if (in->env_ok == 0)
    {
        bits |= ALARM_BIT_ENV;
        if (level < ALARM_NOTICE)
        {
            level = ALARM_NOTICE;
            text  = TXT_ENV;
        }
    }
    /* 保存结果，供 LED / OLED / J1939 读取 */
    s_level = level;
    s_text  = text;
    s_bits  = bits;
    /* 蜂鸣器/提示音不在这里处理，统一放到 main.c 的 LED 任务里；
     * LED 任务和告警判断使用同一份状态（app_alarm_active）。
     */
}

uint8_t app_alarm_level(void)
{
    return s_level;
}

const char *app_alarm_text(void)
{
    return s_text;
}

uint16_t app_alarm_bits(void)
{
    return s_bits;
}

uint8_t app_alarm_active(void)
{
    // 只要有一个报警，就认为是"有报警"
    return (s_level != ALARM_NONE) ? 1u : 0u;
}

/* ---------------- 运行期阈值设置接口（G8） ---------------- */

void app_alarm_set_speed(int16_t notice_kmh, int16_t warn_kmh)
{
    if ((notice_kmh >= 5) && (notice_kmh <= 220))  s_spd_notice = notice_kmh;
    if ((warn_kmh >= 10) && (warn_kmh <= 240))     s_spd_warn   = warn_kmh;

    /* 保证两个阈值的大小顺序；像 {"spd_warn":70} 这种只给报警阈值的
       命令会自动把提示阈值拉到 60                                   */
    if (s_spd_notice >= s_spd_warn) s_spd_notice = (int16_t)(s_spd_warn - 10);
    if (s_spd_notice < 5)           s_spd_notice = 5;
}

void app_alarm_set_coolant(int16_t notice_c)
{
    if ((notice_c >= 20) && (notice_c <= 150)) s_clt_notice = notice_c;
}

void app_alarm_set_roll(int16_t notice_deg)
{
    if ((notice_deg >= 5) && (notice_deg <= 80))
    {
        s_roll_notice = (int16_t)(notice_deg * 10);
    }
}

int16_t app_alarm_speed_notice(void)  { return s_spd_notice;  }
int16_t app_alarm_speed_warn(void)    { return s_spd_warn;    }
int16_t app_alarm_coolant_notice(void){ return s_clt_notice;  }
int16_t app_alarm_roll_notice(void)   { return s_roll_notice; }
