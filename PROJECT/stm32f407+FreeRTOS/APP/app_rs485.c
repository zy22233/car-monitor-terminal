#include "app_rs485.h"
#include "rs485.h"
#include "app_modbus.h"
#include "mb_regs.h"
#include "j1939.h"
#include "app_alarm.h"
#include "usart1.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>
#include <string.h>

/* 200 ms 一个周期；一帧应答最多等 50 ms，帧内空闲 5 ms 算结束 */
#define MB_PERIOD_MS     200u
#define MB_TIMEOUT_MS    50u
#define MB_GAP_MS        5u
#define MB_FAIL_LIMIT    3u
#define MB_READ_QTY      4u

static uint8_t  s_link = RS485_LINK_WAIT;
static uint8_t  s_fail;                 /* 连续失败周期数 */
static uint8_t  s_exc;                  /* 最近一次异常码 */
static uint16_t s_ok;
static uint16_t s_err;
static uint16_t s_sub[MB_READ_QTY];     /* 副板信息 0x0010~0x0013 */
static uint16_t s_last[MB_REG_DISPLAY_NUM];  /* 最近一次写给副板的快照 */

/* 把 J1939 应用层快照逐字段搬到 Modbus 寄存器表，不做任何换算 */
static void mb_fill_display(uint16_t *r)
{
    j1939_input_t in;

    j1939_get_input(&in);

    r[MB_REG_SPD]     = in.speed_x256;
    r[MB_REG_PEDAL]   = (in.pedal_pct <= 100u) ? (uint16_t)in.pedal_pct : 0xFFFFu;
    r[MB_REG_COOLANT] = (uint16_t)in.coolant_c;
    r[MB_REG_AMBIENT] = (uint16_t)in.ambient_c;
    r[MB_REG_HUMI]    = (in.env_ok != 0u) ? (uint16_t)in.humidity_pct : 0xFFFFu;
    r[MB_REG_ROLL]    = (uint16_t)in.roll_d10;
    r[MB_REG_PITCH]   = (uint16_t)in.pitch_d10;
    r[MB_REG_YAW]     = (uint16_t)in.yaw_d10;
    r[MB_REG_ALARM]   = (uint16_t)(((uint16_t)(app_alarm_bits() & 0xFFu) << 8) |
                                   (uint16_t)(in.alarm_level & 0xFFu));
    r[MB_REG_STATUS]  = in.status_bits;
}

/* 发一帧、收一帧、校验。返回 1 = 应答正确 */
static uint8_t mb_xfer(const uint8_t *req, uint16_t n,
                       uint8_t *resp, uint16_t resp_size,
                       uint16_t *rlen, uint8_t *exc)
{
    uint16_t len;

    rs485_send(req, n);
    len = rs485_read_frame(resp, resp_size, MB_TIMEOUT_MS, MB_GAP_MS);
    *rlen = len;
    if (len == 0u) return 0u;

    return (modbus_check_response(req, n, resp, len, exc) == MODBUS_RESP_OK) ? 1u : 0u;
}

static void modbus_task(void *param)
{
    uint8_t  req[40];
    uint8_t  resp[80];
    uint16_t disp[MB_REG_DISPLAY_NUM];
    uint16_t n;
    uint16_t rlen;
    uint8_t  exc;
    uint8_t  ok;
    TickType_t last;

    (void)param;

    last = xTaskGetTickCount();

    for (;;)
    {
        ok  = 1u;
        exc = 0u;

        /* 1. 写整车快照 0x0000~0x0009 */
        mb_fill_display(disp);
        n = modbus_build_write_many(MB_SLAVE_ADDR, 0u, MB_REG_DISPLAY_NUM,
                                    disp, req, sizeof(req));
        if (n == 0u)
        {
            ok = 0u;
        }
        else if (mb_xfer(req, n, resp, sizeof(resp), &rlen, &exc) == 0u)
        {
            ok = 0u;
        }

        /* 2. 读副板信息 0x0010~0x0013 */
        if (ok != 0u)
        {
            n = modbus_build_read(MB_SLAVE_ADDR, MB_REG_FW_VER, MB_READ_QTY,
                                  req, sizeof(req));
            if (n == 0u)
            {
                ok = 0u;
            }
            else if (mb_xfer(req, n, resp, sizeof(resp), &rlen, &exc) == 0u)
            {
                ok = 0u;
            }
            else
            {
                (void)modbus_parse_read(resp, rlen, s_sub, MB_READ_QTY);
            }
        }

        taskENTER_CRITICAL();
        if (ok != 0u)
        {
            if (s_ok < 0xFFFFu) s_ok++;
            s_fail = 0u;
            s_link = RS485_LINK_ONLINE;
            s_exc  = 0u;
            memcpy(s_last, disp, sizeof(s_last));
        }
        else
        {
            if (s_err < 0xFFFFu) s_err++;
            if (s_exc == 0u) s_exc = exc;
            if (s_fail < MB_FAIL_LIMIT) s_fail++;
            if (s_fail >= MB_FAIL_LIMIT) s_link = RS485_LINK_OFFLINE;
        }
        taskEXIT_CRITICAL();

        vTaskDelayUntil(&last, pdMS_TO_TICKS(MB_PERIOD_MS));
    }
}

static const char *link_name(uint8_t link)
{
    if (link == RS485_LINK_ONLINE)  return "ONLINE";
    if (link == RS485_LINK_OFFLINE) return "OFFLINE";
    return "WAIT";
}

void app_rs485_get_status(rs485_status_t *out)
{
    if (out == 0) return;

    taskENTER_CRITICAL();
    out->link       = s_link;
    out->ok         = s_ok;
    out->err        = s_err;
    out->exc        = s_exc;
    out->sub_ver    = s_sub[0];
    out->sub_uptime = s_sub[1];
    out->sub_rx_ok  = s_sub[2];
    out->sub_rx_err = s_sub[3];
    memcpy(out->regs, s_last, sizeof(out->regs));
    taskEXIT_CRITICAL();
}

uint8_t app_rs485_link(void)
{
    return s_link;
}

uint8_t app_rs485_ok(void)
{
    return (s_link == RS485_LINK_ONLINE) ? 1u : 0u;
}

void app_rs485_console(const char *line, uint8_t len)
{
    rs485_status_t st;
    char buf[128];

    if (len < 3u) return;
    if ((line[0] != '$') || (line[1] != 'R') || (line[2] != 'S')) return;

    app_rs485_get_status(&st);

    sprintf(buf, "#RS link=%s ok=%u err=%u exc=%u\r\n",
            link_name(st.link), (unsigned)st.ok, (unsigned)st.err,
            (unsigned)st.exc);
    usart1_puts(buf);

    sprintf(buf, "#RS sub ver=%u.%u up=%us rxok=%u rxerr=%u\r\n",
            (unsigned)(st.sub_ver >> 8), (unsigned)(st.sub_ver & 0xFFu),
            (unsigned)st.sub_uptime, (unsigned)st.sub_rx_ok,
            (unsigned)st.sub_rx_err);
    usart1_puts(buf);

    sprintf(buf, "#RS spd=%u pedal=%u cool=%d amb=%d humi=%u roll=%d pitch=%d yaw=%d alarm=0x%04X status=0x%02X\r\n",
            (unsigned)st.regs[MB_REG_SPD], (unsigned)st.regs[MB_REG_PEDAL],
            (int)(int16_t)st.regs[MB_REG_COOLANT],
            (int)(int16_t)st.regs[MB_REG_AMBIENT],
            (unsigned)st.regs[MB_REG_HUMI],
            (int)(int16_t)st.regs[MB_REG_ROLL],
            (int)(int16_t)st.regs[MB_REG_PITCH],
            (int)(int16_t)st.regs[MB_REG_YAW],
            (unsigned)st.regs[MB_REG_ALARM],
            (unsigned)st.regs[MB_REG_STATUS]);
    usart1_puts(buf);
}

void app_rs485_start(void)
{
    rs485_init(MB_BAUD);
    usart1_add_cmd_hook(app_rs485_console);
    xTaskCreate((TaskFunction_t)modbus_task, "modbus", 384, NULL, 2, NULL);
}
