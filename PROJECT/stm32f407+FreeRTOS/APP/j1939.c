#include "j1939.h"
#include "app_alarm.h"
#include "app_blackbox.h"
#include "sysmon.h"
#include "can1.h"
#include "iwdg.h"
#include "FreeRTOS.h"
#include "task.h"

/* 广播调度周期：20 ms */
#define J1939_TICK_MS      20u
#define TICKS_100MS        5u
#define TICKS_200MS        10u
#define TICKS_1000MS       50u

static j1939_input_t     s_in;
static volatile uint32_t s_req_pgn;     /* 总线上待处理的请求 */
static uint16_t          s_tx;

uint32_t j1939_make_id(uint8_t prio, uint32_t pgn, uint8_t sa)
{
    uint32_t pf = (pgn >> 8) & 0xFFu;
    /* PDU1 把目标地址放在 PS 里，PDU2 则在 PS 放组扩展 */
    uint32_t ps = (pf < 240u) ? (uint32_t)sa : (pgn & 0xFFu);

    return (((uint32_t)prio & 0x07u) << 26)
         | (pf << 16)
         | (ps << 8)
         | (uint32_t)sa;
}

void j1939_set_input(const j1939_input_t *in)
{
    if (in == 0) return;
    taskENTER_CRITICAL();
    s_in = *in;
    taskEXIT_CRITICAL();
}

void j1939_get_input(j1939_input_t *out)
{
    if (out == 0) return;
    taskENTER_CRITICAL();
    *out = s_in;
    taskEXIT_CRITICAL();
}

/* 1 degC/bit，偏移 -40，0xFF = 不可用 */
static uint8_t enc_temp(int16_t c)
{
    int32_t v = (int32_t)c + 40;

    if (v < 0)   v = 0;
    if (v > 250) v = 250;
    return (uint8_t)v;
}

/* 0.4 %/bit -> 百分比 * 2.5 */
static uint8_t enc_humi(uint8_t pct)
{
    uint32_t v = (uint32_t)pct * 5u / 2u;

    if (v > 250u) v = 250u;
    return (uint8_t)v;
}

static void fill_na(uint8_t *b, uint8_t from, uint8_t to)
{
    uint8_t i;
    for (i = from; i <= to; i++) b[i] = 0xFFu;
}

static uint8_t send_et1(const j1939_input_t *in)
{
    uint8_t b[8];

    if (!in->valid || !in->env_ok)
    {
        fill_na(b, 0, 7);
    }
    else
    {
        b[0] = enc_temp(in->coolant_c);
        fill_na(b, 1, 7);
    }
    return can1_send(j1939_make_id(J1939_PRIO_DEFAULT, J1939_PGN_ET1, J1939_SA), b, 8);
}

static uint8_t send_vs(const j1939_input_t *in)
{
    uint8_t b[8];

    if (!in->valid)
    {
        fill_na(b, 0, 7);
    }
    else
    {
        b[0] = (uint8_t)(in->speed_x256 & 0xFFu);
        b[1] = (uint8_t)(in->speed_x256 >> 8);
        b[2] = 0x3Cu;                 /* 巡航关闭，制动/离合为 N/A */
        b[3] = sysmon_stage();        /* 调试探针：传感器任务所处阶段 */
        b[4] = (uint8_t)(sysmon_beats(0u) & 0xFFu);  /* 传感器心跳计数低字节 */
        b[5] = 0xFFu;                 /* PTO 为 N/A                    */
        b[6] = in->pedal_pct;         /* 远程油门踏板                  */
        b[7] = sysmon_diag_byte();    /* 监控存活探针，见 sysmon       */
    }
    return can1_send(j1939_make_id(J1939_PRIO_VS, J1939_PGN_VS, J1939_SA), b, 8);
}

static uint8_t send_amb(const j1939_input_t *in)
{
    uint8_t b[8];

    if (!in->valid || !in->env_ok)
    {
        fill_na(b, 0, 7);
    }
    else
    {
        b[0] = enc_temp(in->ambient_c);
        b[1] = 0xFFu;                 /* 进气温度 N/A                */
        b[2] = 0xFFu;                 /* 大气压力 N/A                */
        b[3] = 0xFFu;                 /* 增压压力 N/A                */
        b[4] = enc_humi(in->humidity_pct);
        fill_na(b, 5, 7);
    }
    /* 把诊断字节放进空闲字节：故障类型（5=栈溢出、6=malloc 失败、
       4=任务饿死、0xFF 无故障）以及出故障任务名的前两个字符，
       见 sysmon.h                                                     */
    b[1] = sysmon_fault_code();
    b[2] = (uint8_t)sysmon_task_name(sysmon_fault_task())[0];
    b[3] = (uint8_t)sysmon_task_name(sysmon_fault_task())[1];
    return can1_send(j1939_make_id(J1939_PRIO_DEFAULT, J1939_PGN_AMB, J1939_SA), b, 8);
}

static uint8_t send_propb(const j1939_input_t *in)
{
    uint8_t b[8];

    if (!in->valid)
    {
        fill_na(b, 0, 7);
    }
    else
    {
        b[0] = (uint8_t)((uint16_t)in->roll_d10 & 0xFFu);
        b[1] = (uint8_t)((uint16_t)in->roll_d10 >> 8);
        b[2] = (uint8_t)((uint16_t)in->pitch_d10 & 0xFFu);
        b[3] = (uint8_t)((uint16_t)in->pitch_d10 >> 8);
        b[4] = (uint8_t)((uint16_t)in->yaw_d10 & 0xFFu);
        b[5] = (uint8_t)((uint16_t)in->yaw_d10 >> 8);
        /* B6[1:0] 告警等级，B6[3:2] 复位原因（0 上电/1 软件/2 看门狗/3
           栈溢出），B6[7:4] 故障任务索引（0xF = 无）——诊断位，
           见 docs/J1939 协议 v1.1 说明                               */
        b[6] = (uint8_t)((in->alarm_level & 0x03u)
                       | ((uint8_t)sysmon_reset_cause() << 2)
                       | ((sysmon_fault_task() & 0x0Fu) << 4));
        b[7] = in->status_bits;
    }
    return can1_send(j1939_make_id(J1939_PRIO_DEFAULT, J1939_PGN_PROPB, J1939_SA), b, 8);
}

uint8_t j1939_send_pgn(uint32_t pgn)
{
    j1939_input_t snap;
    uint8_t ok;

    taskENTER_CRITICAL();
    snap = s_in;
    taskEXIT_CRITICAL();

    switch (pgn)
    {
        case J1939_PGN_ET1:   ok = send_et1(&snap);   break;
        case J1939_PGN_VS:    ok = send_vs(&snap);    break;
        case J1939_PGN_AMB:   ok = send_amb(&snap);   break;
        case J1939_PGN_PROPB: ok = send_propb(&snap); break;
        default:              return 0;
    }
    if (ok) s_tx++;
    return ok;
}

static uint32_t id_to_pgn(uint32_t id)
{
    uint8_t  pf = (uint8_t)((id >> 16) & 0xFFu);
    uint8_t  ps = (uint8_t)((id >> 8)  & 0xFFu);
    uint32_t dp = (id >> 24) & 0x01u;

    if (pf < 240u) return (dp << 16) | ((uint32_t)pf << 8);      /* PDU1 */
    return (dp << 16) | ((uint32_t)pf << 8) | ps;                /* PDU2 */
}

/* ---------------- 阈值掉电保存（内部 Flash） ----------------------------
 * PGN 65281 设置的阈值存在 Flash 第 3 扇区（0x0800C000，16 KB）。
 * 当前镜像结束在 0x0800A000 以下，所以这个扇区是空闲的；以后程序变大
 * 也要保持这样。烧录时整片擦除会顺带删掉这条记录，这没关系：板子会
 * 回退到 app_alarm.h 里的默认值。
 */
#define ALARM_CFG_ADDR      0x0800C000UL
#define ALARM_CFG_SECTOR    3u
#define ALARM_CFG_MAGIC     0x414C524DUL   /* "ALRM" */

typedef struct
{
    uint32_t magic;
    int16_t  spd_notice;
    int16_t  spd_warn;
    int16_t  clt_notice;
    int16_t  roll_d10;
    uint32_t check;
} alarm_cfg_t;

typedef union
{
    alarm_cfg_t cfg;
    uint32_t    words[4];
} alarm_cfg_u;

/* 链接器符号：代码镜像的末尾，用来做防止被覆盖的检查 */
extern uint32_t Image$$ER_IROM1$$Limit;

static void flash_wait_ready(void)
{
    while ((FLASH->SR & FLASH_SR_BSY) != 0u)
    {
        /* 扇区擦除耗时可能超过 2 s 的 IWDG 周期。此时 CPU 是正常的，
           只是在等 Flash 单元，所以轮询期间要继续喂狗。              */
        iwdg_reload();
    }
}

static void flash_clear_flags(void)
{
    FLASH->SR = FLASH_SR_EOP | FLASH_SR_WRPERR | FLASH_SR_PGAERR
              | FLASH_SR_PGPERR | FLASH_SR_PGSERR;
}

static void flash_unlock(void)
{
    if ((FLASH->CR & FLASH_CR_LOCK) != 0u)
    {
        FLASH->KEYR = 0x45670123UL;
        FLASH->KEYR = 0xCDEF89ABUL;
    }
}

static uint8_t flash_erase_cfg_sector(void)
{
    flash_wait_ready();

    FLASH->CR &= ~FLASH_CR_PSIZE;
    FLASH->CR |= FLASH_CR_PSIZE_1;          /* 32 位并行度 */
    FLASH->CR |= FLASH_CR_SER;
    FLASH->CR &= ~FLASH_CR_SNB;
    FLASH->CR |= ((uint32_t)ALARM_CFG_SECTOR << 3);
    FLASH->CR |= FLASH_CR_STRT;

    flash_wait_ready();
    FLASH->CR &= ~FLASH_CR_SER;

    return (FLASH->SR & (FLASH_SR_WRPERR | FLASH_SR_PGAERR |
                         FLASH_SR_PGPERR | FLASH_SR_PGSERR)) ? 1u : 0u;
}

static uint8_t flash_write_cfg(const uint32_t *data)
{
    uint8_t i;

    FLASH->CR &= ~FLASH_CR_PSIZE;
    FLASH->CR |= FLASH_CR_PSIZE_1;

    for (i = 0u; i < 4u; i++)
    {
        flash_wait_ready();
        FLASH->CR |= FLASH_CR_PG;
        *(volatile uint32_t *)(ALARM_CFG_ADDR + ((uint32_t)i * 4u)) = data[i];
        flash_wait_ready();
        FLASH->CR &= ~FLASH_CR_PG;

        if (*(volatile uint32_t *)(ALARM_CFG_ADDR + ((uint32_t)i * 4u)) != data[i])
        {
            return 1u;
        }
    }
    return 0u;
}

/* 在 j1939_start() 里调用一次，此时调度器还没启动 */
static void alarm_cfg_load(void)
{
    const alarm_cfg_u *saved = (const alarm_cfg_u *)ALARM_CFG_ADDR;

    if (saved->cfg.magic != ALARM_CFG_MAGIC) return;
    if (saved->cfg.check != (saved->words[0] + saved->words[1] + saved->words[2])) return;

    app_alarm_set_speed(saved->cfg.spd_notice, saved->cfg.spd_warn);
    app_alarm_set_coolant(saved->cfg.clt_notice);
    app_alarm_set_roll((int16_t)(saved->cfg.roll_d10 / 10));
}

/* 收到有效的 PGN 65281 命令后调用；内容没变时跳过擦除 */
static void alarm_cfg_save(void)
{
    alarm_cfg_u cfg;
    const alarm_cfg_u *old = (const alarm_cfg_u *)ALARM_CFG_ADDR;
    uint32_t primask;

    cfg.cfg.magic      = ALARM_CFG_MAGIC;
    cfg.cfg.spd_notice = app_alarm_speed_notice();
    cfg.cfg.spd_warn   = app_alarm_speed_warn();
    cfg.cfg.clt_notice = app_alarm_coolant_notice();
    cfg.cfg.roll_d10   = app_alarm_roll_notice();
    cfg.cfg.check      = 0u;
    cfg.cfg.check      = cfg.words[0] + cfg.words[1] + cfg.words[2];

    if ((old->words[0] == cfg.words[0]) && (old->words[1] == cfg.words[1]) &&
        (old->words[2] == cfg.words[2]) && (old->words[3] == cfg.words[3]))
    {
        return;   /* 没有变化，不要磨损 Flash */
    }

    /* 绝不能擦除已经被代码镜像占用的扇区 */
    if ((uint32_t)(&Image$$ER_IROM1$$Limit) > ALARM_CFG_ADDR) return;

    primask = __get_PRIMASK();
    __disable_irq();

    flash_unlock();
    flash_clear_flags();
    if (flash_erase_cfg_sector() == 0u)
    {
        flash_write_cfg(cfg.words);
    }
    FLASH->CR |= FLASH_CR_LOCK;

    if (primask == 0u) __enable_irq();
}

void j1939_on_rx(uint32_t id, const uint8_t *data, uint8_t len)
{
    uint32_t pgn;

    if (data == 0) return;

    pgn = id_to_pgn(id);

    /* PGN 65281：PC 工具下发的阈值命令（SA 0xF9）。
       B1 车速提示阈值，B2 车速报警阈值，B3 水温提示阈值，B4 侧倾
       提示阈值（单位度），B5 魔数 0xA5，B6..B8 保留。各设置函数会做
       钳位，所以超出范围的字节会被忽略，不会破坏告警逻辑。             */
    if (pgn == J1939_PGN_CMD)
    {
        if ((len >= 8u) && (data[4] == J1939_CMD_MAGIC))
        {
            app_alarm_set_speed((int16_t)data[0], (int16_t)data[1]);
            app_alarm_set_coolant((int16_t)data[2]);
            app_alarm_set_roll((int16_t)data[3]);
            alarm_cfg_save();          /* 掉电后仍能保留 */
            app_blackbox_log_threshold(BB_SRC_CAN);
        }
        return;
    }

    if ((len < 3u) || (pgn != J1939_PGN_REQUEST)) return;

    /* 请求的 PGN 是 24 位小端值 */
    pgn = (uint32_t)data[0]
        | ((uint32_t)data[1] << 8)
        | ((uint32_t)data[2] << 16);

    if ((pgn == J1939_PGN_ET1) || (pgn == J1939_PGN_VS) ||
        (pgn == J1939_PGN_AMB) || (pgn == J1939_PGN_PROPB))
    {
        s_req_pgn = pgn;          /* 调度器会在一个周期内应答 */
    }
}

uint16_t j1939_tx_count(void)
{
    return s_tx;
}

static void j1939_task(void *param)
{
    uint32_t t = 0;
    uint32_t req;

    (void)param;
    vTaskDelay(pdMS_TO_TICKS(100));       /* 等第一次采样稳定下来 */

    for (;;)
    {
        sysmon_heartbeat(SYSMON_TASK_J1939);

        req = s_req_pgn;
        if (req != 0)
        {
            s_req_pgn = 0;
            j1939_send_pgn(req);
        }

        if ((t % TICKS_100MS) == 0)  j1939_send_pgn(J1939_PGN_VS);
        if ((t % TICKS_200MS) == 0)  j1939_send_pgn(J1939_PGN_PROPB);
        if ((t % TICKS_1000MS) == 0)
        {
            j1939_send_pgn(J1939_PGN_ET1);
            j1939_send_pgn(J1939_PGN_AMB);
        }

        t++;
        vTaskDelay(pdMS_TO_TICKS(J1939_TICK_MS));
    }
}

void j1939_start(void)
{
    alarm_cfg_load();              /* 恢复 PGN 65281 保存过的阈值 */
    xTaskCreate((TaskFunction_t)j1939_task, "j1939", 256, NULL, 2, NULL);
}
