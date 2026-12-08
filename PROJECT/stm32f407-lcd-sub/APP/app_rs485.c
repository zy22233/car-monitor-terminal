#include "app_rs485.h"
#include "app_modbus.h"
#include "app_ui.h"
#include "applog.h"
#include "sysmon.h"
#include "usart1.h"
#include "rs485.h"
#include "dht11.h"
#include "delay.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>
#include <string.h>

/* 一帧之内字节是连续的，帧和帧之间有空闲。19200 波特下 Modbus 规定的
   帧间空闲是 3.5 个字符 = 2.03 ms；系统节拍是 1 ms，这里取 3 ms：
   帧内不会误判成两帧，应答也只比理论值晚 1 ms。                   */
#define RS485_FRAME_GAP_MS      3u
#define RS485_IDLE_WAIT_MS      50u    /* 没有帧时最长阻塞多久，到点回去喂心跳 */
#define RS485_LINK_TIMEOUT_MS   1000u  /* 这么久没收到合法帧，就认为主板离线 */

/* 1 = 把收发的每一帧以十六进制打到调试串口。联调时开着最直观；
   联调完改成 0，省掉每帧约 10 ms 的串口时间。RS485 链路本身不受影响。 */
#define RS485_DEBUG_ECHO        1

static uint16_t s_regs[MB_REG_NUM];            /* 从站寄存器表 */
static uint16_t s_rx_ok;
static uint16_t s_rx_err;
static uint16_t s_raw;                          /* 收到的原始帧数（不管校验） */

static volatile uint8_t     s_have_frame;
static volatile TickType_t  s_last_frame;      /* 最近一次合法帧的时刻 */

#if RS485_DEBUG_ECHO
/* "[RX] 01 10 00 00 ..."：一行打完一帧。先应答再打印，不拖慢应答。 */
static void dump_frame(const char *tag, const uint8_t *f, uint16_t n)
{
    static const char hex[] = "0123456789ABCDEF";
    char    line[12u + 3u * MODBUS_REQ_MAX];
    uint16_t i = 0;
    uint16_t k;

    line[i++] = '[';
    line[i++] = tag[0];
    line[i++] = tag[1];
    line[i++] = ']';
    line[i++] = ' ';
    for (k = 0; (k < n) && (k < MODBUS_REQ_MAX); k++)
    {
        line[i++] = hex[f[k] >> 4];
        line[i++] = hex[f[k] & 0x0Fu];
        line[i++] = ' ';
    }
    line[i++] = '\r';
    line[i++] = '\n';
    usart1_write(line, i);
}
#endif

/* 调试串口命令 "$RS"：打印链路状态、统计和整张寄存器表 */
static void rs485_cmd(const char *line, uint8_t len)
{
    char     buf[64];
    uint16_t i;
    uint8_t  b[5];
    int8_t   rc;
    uint8_t  s70, s200, s480;

    /* ---- DHT11 selftest on PG9, same protocol as the main board ---- */
    if ((len >= 4u) && (line[0] == '$') && (line[1] == 'E') &&
        (line[2] == 'N') && (line[3] == 'V'))
    {
        b[0] = 0u; b[1] = 0u; b[2] = 0u; b[3] = 0u; b[4] = 0u;
        dht11_init();
        rc = dht11_read(b);
        sprintf(buf, "#ENV rc=%d raw=%02X %02X %02X %02X %02X\r\n",
                (int)rc, b[0], b[1], b[2], b[3], b[4]);
        usart1_puts(buf);
        return;
    }

    if ((len >= 5u) && (line[0] == '$') && (line[1] == 'W') &&
        (line[2] == 'I') && (line[3] == 'R') && (line[4] == 'E'))
    {
        /* 1-Wire reset: pull low 480 us, release, sample at 70/200/480 us.
           A DS18B20 would answer with a presence pulse 15..60 us later. */
        taskENTER_CRITICAL();
        GPIOG->MODER = (GPIOG->MODER & ~(3u << 18)) | (1u << 18);
        GPIOG->ODR  &= ~(1u << 9);
        taskEXIT_CRITICAL();
        delay_us(480u);

        taskENTER_CRITICAL();
        GPIOG->MODER &= ~(3u << 18);
        taskEXIT_CRITICAL();
        delay_us(70u);
        s70  = (uint8_t)((GPIOG->IDR >> 9) & 1u);
        delay_us(130u);
        s200 = (uint8_t)((GPIOG->IDR >> 9) & 1u);
        delay_us(280u);
        s480 = (uint8_t)((GPIOG->IDR >> 9) & 1u);

        sprintf(buf, "#WIRE presence=%u s70=%u s200=%u s480=%u\r\n",
                (s70 == 0u) ? 1u : 0u, (unsigned)s70,
                (unsigned)s200, (unsigned)s480);
        usart1_puts(buf);
        return;
    }

    if ((len >= 4u) && (line[0] == '$') && (line[1] == 'P') &&
        (line[2] == 'I') && (line[3] == 'N'))
    {
        sprintf(buf, "#PIN gpioG_clk=%u moder=%u pupdr=%u odr=%u idr=%u\r\n",
                (unsigned)((RCC->AHB1ENR & RCC_AHB1ENR_GPIOGEN) ? 1u : 0u),
                (unsigned)((GPIOG->MODER  >> 18) & 3u),
                (unsigned)((GPIOG->PUPDR  >> 18) & 3u),
                (unsigned)((GPIOG->ODR    >>  9) & 1u),
                (unsigned)((GPIOG->IDR    >>  9) & 1u));
        usart1_puts(buf);
        return;
    }

    if ((len != 3u) || (line[1] != 'R') || (line[2] != 'S')) return;

    usart1_puts("RS485 slave, Modbus RTU, addr=1, 19200 8N1\r\n");
    sprintf(buf, "link=%s ok=%u err=%u raw=%u\r\n",
            (app_rs485_link() == RS485_LINK_ONLINE)  ? "ONLINE"  :
            (app_rs485_link() == RS485_LINK_OFFLINE) ? "OFFLINE" : "WAIT",
            s_rx_ok, s_rx_err, s_raw);
    usart1_puts(buf);

    for (i = 0; i < MB_REG_NUM; i++)
    {
        const uint16_t r = s_regs[i];

        sprintf(buf, "  [%04X] %5d  %04X\r\n", i, (int)(int16_t)r, r);
        usart1_puts(buf);
    }
}

uint8_t app_rs485_link(void)
{
    if (s_have_frame == 0u) return RS485_LINK_WAIT;

    if ((xTaskGetTickCount() - s_last_frame) < pdMS_TO_TICKS(RS485_LINK_TIMEOUT_MS))
    {
        return RS485_LINK_ONLINE;
    }
    return RS485_LINK_OFFLINE;
}

void app_rs485_stats(uint16_t *rx_ok, uint16_t *rx_err)
{
    if (rx_ok  != 0) *rx_ok  = s_rx_ok;
    if (rx_err != 0) *rx_err = s_rx_err;
}

static void rs485_task(void *param)
{
    uint8_t  req[MODBUS_REQ_MAX];
    uint8_t  resp[MODBUS_RESP_MAX];
    uint16_t n;
    uint16_t resp_len;
    uint32_t next_sec = 0;              /* 下一次刷新运行时间寄存器的时刻 */

    (void)param;

    for (;;)
    {
        sysmon_heartbeat(SYSMON_TASK_MODBUS);

        usart1_poll();                  /* 调试串口的 "$RS" 命令 */

        n = rs485_read_frame(req, sizeof(req), RS485_IDLE_WAIT_MS, RS485_FRAME_GAP_MS);
        if (n > 0u)
        {
            s_raw++;
#if RS485_DEBUG_ECHO
            /* 先把收到的原始字节打出来：线路上一有东西就能看见，
               不管地址和 CRC 对不对，方便区分“没收到”和“收到乱码”。 */
            dump_frame("RX", req, n);
#endif
            resp_len = modbus_slave_handle(req, n, s_regs, MB_REG_NUM,
                                           resp, sizeof(resp));

            if (resp_len > 0u)          /* 合法帧：应答、记时刻、交给界面 */
            {
                s_rx_ok++;
                s_regs[MB_REG_RX_OK] = s_rx_ok;
                s_last_frame  = xTaskGetTickCount();
                s_have_frame  = 1u;

                rs485_send(resp, resp_len);

#if RS485_DEBUG_ECHO
                dump_frame("TX", resp, resp_len);
#endif
                if ((req[1] == MODBUS_FC_WRITE_ONE) || (req[1] == MODBUS_FC_WRITE_MANY))
                {
                    app_ui_set_data(&s_regs[0]);
                }
            }
            else if (req[0] == MB_SLAVE_ADDR)   /* 是发给我的，但校验不过 */
            {
                s_rx_err++;
                s_regs[MB_REG_RX_ERR] = s_rx_err;
                if ((s_rx_err % 50u) == 1u)     /* 太密集时只记第一条 */
                {
                    applog(APPLOG_E_MODBUS_CRC, "modbus");
                }
            }
        }

        /* 运行时间寄存器每秒更新一次 */
        if ((int32_t)(xTaskGetTickCount() - next_sec) >= 0)
        {
            next_sec = xTaskGetTickCount() + pdMS_TO_TICKS(1000u);
            s_regs[MB_REG_UPTIME] = (uint16_t)(xTaskGetTickCount() / pdMS_TO_TICKS(1000u));
        }
    }
}

void app_rs485_start(void)
{
    BaseType_t ret;
    uint16_t   i;

    memset(s_regs, 0, sizeof(s_regs));
    /* 还没有数据时整车数据全部是"不可用"，界面据此显示 -- */
    for (i = 0; i < MB_REG_DISPLAY_NUM; i++)
    {
        s_regs[i] = 0xFFFFu;
    }
    s_regs[MB_REG_FW_VER] = MB_FW_VERSION;

    usart1_init();                      /* 调试串口，115200 8N1 */
    usart1_set_cmd_hook(rs485_cmd);

    rs485_init(MB_BAUD);

    /* 优先级 3：比界面高。主板发来请求时，要能立刻打断画屏去应答 */
    ret = xTaskCreate((TaskFunction_t)rs485_task,
                      (const char    *)"modbus",
                      (uint16_t       )512,
                      (void          *)NULL,
                      (UBaseType_t    )3,
                      (TaskHandle_t  *)NULL);
    configASSERT(ret == pdPASS);
}
