#include "rs485_test.h"
#include "rs485.h"
#include "usart1.h"
#include "stm32f4xx.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>

#if RST_BOARD_PROBE
/* Board capability probe: asks every peripheral the main firmware relies on
   and prints what actually answers. Only the main project has these drivers,
   so the sub project keeps RST_BOARD_PROBE = 0 and skips the includes.     */
#include "delay.h"
#include "iic.h"
#include "mpu6050.h"
#include "dht11.h"
#include "adc_pot.h"
#include "w25q128.h"
#include "can1.h"
#include "usart3.h"
#include "esp8266.h"
#endif

/* 与正式固件一致的链路参数：19200 8N1，方向脚 PG8（1 发送 / 0 接收） */
#define RST_BAUD        19200u
#define RST_FRAME_LEN   8u
#define RST_PERIOD_MS   300u    /* 主机发帧周期 */
#define RST_TIMEOUT_MS  100u    /* 主机等应答的上限 */
#define RST_SLAVE_WAIT  200u    /* 从机没收到帧时最长阻塞多久 */
#define RST_GAP_MS      5u      /* 帧内空闲超过这个值就算一帧结束 */
#define RST_STAT_MS     2000u   /* 统计行打印周期 */

#define RST_SEQ_ANY     0xFFFFu /* 从机不核对序号 */

static uint16_t s_tx;    /* 发出的帧数 */
static uint16_t s_rx;    /* 收到的帧数（不论内容） */
static uint16_t s_ok;    /* 校验通过并正确配对的帧数 */
static uint16_t s_err;   /* 超时 / 校验不过的次数 */
static uint16_t s_raw;   /* 收到的字节总数（不管对不对，诊断用） */

/* 一行打完一帧的十六进制 */
static void hex_dump(const char *tag, const uint8_t *f, uint16_t n)
{
    static const char hex[] = "0123456789ABCDEF";
    char     line[192];
    uint16_t i = 0;
    uint16_t k;

    while ((tag[i] != '\0') && (i < 16u)) { line[i] = tag[i]; i++; }
    line[i++] = ' ';
    for (k = 0; (k < n) && (k < 32u); k++)
    {
        line[i++] = hex[f[k] >> 4];
        line[i++] = hex[f[k] & 0x0Fu];
        line[i++] = ' ';
    }
    line[i++] = '\r';
    line[i++] = '\n';
    usart1_write(line, i);
}

static uint8_t frame_sum(const uint8_t *f)
{
    uint8_t  s = 0;
    uint16_t i;

    for (i = 0; i < (RST_FRAME_LEN - 1u); i++) s = (uint8_t)(s + f[i]);
    return s;
}

static void build_frame(uint8_t *f, uint16_t seq)
{
    f[0] = 0xA5u;
    f[1] = 0x5Au;
    f[2] = (uint8_t)(seq & 0xFFu);
    f[3] = (uint8_t)(seq >> 8);
    f[4] = 0x11u;
    f[5] = 0x22u;
    f[6] = 0x33u;
    f[7] = frame_sum(f);
}

/* seq 传 RST_SEQ_ANY 表示不核对序号（从机用） */
static uint8_t frame_ok(const uint8_t *f, uint16_t n, uint16_t seq)
{
    if (n != RST_FRAME_LEN) return 0u;
    if ((f[0] != 0xA5u) || (f[1] != 0x5Au)) return 0u;
    if (f[7] != frame_sum(f)) return 0u;
    if (seq != RST_SEQ_ANY)
    {
        if (f[2] != (uint8_t)(seq & 0xFFu)) return 0u;
        if (f[3] != (uint8_t)(seq >> 8))    return 0u;
    }
    return 1u;
}

static void report(void)
{
    char     buf[96];
    uint16_t ore = 0;
    uint16_t fe  = 0;

    sprintf(buf, "# tx=%u rx=%u ok=%u err=%u raw=%u pend=%u\r\n",
            (unsigned)s_tx, (unsigned)s_rx, (unsigned)s_ok,
            (unsigned)s_err, (unsigned)s_raw, (unsigned)rs485_rx_pending());
    usart1_puts(buf);

    /* 物理层自检，每 2 s 一次：
       dir  = PG8 电平，空闲必须是 0（接收）
       RO   = PA3 电平，即收发器 RO。空闲应为 1；一直是 0 说明 RO 被
              拉死或收发器没使能（跳线 / 方向脚 / 供电）
       TXpin= PA2 电平，空闲应为 1
       brr  = 波特率寄存器，19200 时为 0x088C
       ore  = 溢出次数：在涨说明软件取字节太慢
       fe   = 帧格式错次数：在涨说明波特率不对 / A-B 接反 / 干扰      */
    rs485_err_counts(&ore, &fe);
    sprintf(buf, "# dir=%u RO=%u TXpin=%u brr=0x%04X ore=%u fe=%u\r\n",
            (unsigned)((GPIOG->IDR & GPIO_Pin_8) ? 1u : 0u),
            (unsigned)((GPIOA->IDR & GPIO_Pin_3) ? 1u : 0u),
            (unsigned)((GPIOA->IDR & GPIO_Pin_2) ? 1u : 0u),
            (unsigned)(USART2->BRR & 0xFFFFu), (unsigned)ore, (unsigned)fe);
    usart1_puts(buf);
}

/* 主机：发一帧、等应答、核对 */
static void master_task(void *param)
{
    uint8_t    tx[RST_FRAME_LEN];
    uint8_t    rx[32];
    uint16_t   seq = 0;
    uint16_t   n;
    char       buf[64];
    TickType_t last;

    (void)param;

    vTaskDelay(pdMS_TO_TICKS(500u));    /* 等对端上电 */
    last = xTaskGetTickCount();

    for (;;)
    {
        build_frame(tx, seq);
        rs485_send(tx, RST_FRAME_LEN);          /* 内部会先清接收缓冲 */
#if RST_FORCE_DE
        GPIO_SetBits(GPIOG, GPIO_Pin_8);        /* 定位用：发完立刻把 DE 顶回去 */
#endif
        s_tx++;

        n = rs485_read_frame(rx, sizeof(rx), RST_TIMEOUT_MS, RST_GAP_MS);
        if (n == 0u)
        {
            s_err++;
            sprintf(buf, "M seq=%u TIMEOUT\r\n", (unsigned)seq);
            usart1_puts(buf);
        }
        else
        {
            s_raw = (uint16_t)(s_raw + n);
            s_rx++;
            if (frame_ok(rx, n, seq) != 0u)
            {
                s_ok++;
                sprintf(buf, "M seq=%u OK\r\n", (unsigned)seq);
                usart1_puts(buf);
            }
            else
            {
                s_err++;
                sprintf(buf, "M seq=%u BAD n=%u\r\n", (unsigned)seq, (unsigned)n);
                usart1_puts(buf);
                hex_dump("   rx:", rx, n);
            }
        }

        seq++;
        vTaskDelayUntil(&last, pdMS_TO_TICKS(RST_PERIOD_MS));
    }
}

/* 从机：收到合法帧就原样回发 */
static void slave_task(void *param)
{
    uint8_t  rx[32];
    uint16_t n;
    char     buf[32];

    (void)param;

    for (;;)
    {
        n = rs485_read_frame(rx, sizeof(rx), RST_SLAVE_WAIT, RST_GAP_MS);
        if (n == 0u) continue;

        s_raw = (uint16_t)(s_raw + n);
        s_rx++;

        sprintf(buf, "S n=%u\r\n", (unsigned)n);
        usart1_puts(buf);
        hex_dump("   rx:", rx, n);

        if (frame_ok(rx, n, RST_SEQ_ANY) != 0u)
        {
            rs485_send(rx, RST_FRAME_LEN);
            s_tx++;
            s_ok++;
            usart1_puts("   -> echo\r\n");
        }
        else
        {
            s_err++;
            usart1_puts("   -> 丢弃\r\n");
        }
    }
}

/* 诊断灯 PF9：测试模式不启动正式固件，led_init() 从未调用，板上的 LED
   不会亮，肉眼无法判断 MCU 到底在不在跑。这里自己配 PF9：
     s_ok == 0  -> 1 Hz 慢闪（MCU 在跑，但一帧合法数据都没收到）
     s_ok  > 0  -> 5 Hz 快闪（在跑，而且收/发通了）
     完全不亮   -> MCU 没运行（复位 / 没烧进去 / 时钟没起来）      */
static void diag_led_init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOF, ENABLE);

    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin   = GPIO_Pin_9;
    gpio.GPIO_Mode  = GPIO_Mode_OUT;
    gpio.GPIO_OType = GPIO_OType_PP;
    gpio.GPIO_PuPd  = GPIO_PuPd_UP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOF, &gpio);
}

/* 22:30 diagnostic: drive DI(PA2) as a plain GPIO output and hold it low.
   Combined with PG8 high (RST_FORCE_DE=1) the SP3485 driver must output the
   dominant level on A/B forever, so the listening board sees a break and its
   fe counter climbs. No multimeter needed.
   USART2 TX is sacrificed for this test; the board must run as SLAVE, and
   since PG8 is high its receiver is off, so it never answers.            */
static void diag_force_di_low(void)
{
    GPIO_InitTypeDef gpio;

    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin   = GPIO_Pin_2;
    gpio.GPIO_Mode  = GPIO_Mode_OUT;
    gpio.GPIO_OType = GPIO_OType_PP;
    gpio.GPIO_PuPd  = GPIO_PuPd_NOPULL;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio);

    GPIO_ResetBits(GPIOA, GPIO_Pin_2);    /* DI = 0 -> dominant on A/B */
}

static void diag_led_task(void *param)
{
    (void)param;

    for (;;)
    {
        GPIOF->ODR ^= GPIO_Pin_9;
        vTaskDelay(pdMS_TO_TICKS((s_ok != 0u) ? 100u : 500u));
    }
}

static void stat_task(void *param)
{
    (void)param;

    for (;;)
    {
        vTaskDelay(pdMS_TO_TICKS(RST_STAT_MS));
        report();
    }
}

#if RST_BOARD_PROBE
/* Ask every peripheral the main firmware depends on and print what answers.
   Lets us tell, without reading any silkscreen, whether this board really has
   MPU6050 / DHT11 / ADC pots / W25Q128 / CAN transceiver / ESP8266.        */
static void probe_task(void *param)
{
    char     buf[128];
    uint8_t  addr;
    uint8_t  who = 0;
    uint8_t  dht[5];
    int8_t   rc;
    uint16_t id;
    uint16_t mv;
    uint16_t raw;
    char     ver[40];
    uint8_t  can_ok;

    (void)param;

    delay_init(168);                 /* DWT us delay, needed by I2C/DHT11 */
    usart1_puts("\r\n===== BOARD PROBE =====\r\n");

    /* ---- I2C bus scan on PB8/PB9 ---- */
    iic_init();
    usart1_puts("[I2C] scan:");
    if (iic_lock(200))
    {
        for (addr = 0x02u; addr < 0x7Fu; addr++)
        {
            iic_start();
            if (iic_write_byte((uint8_t)(addr << 1)) == 0u)   /* 0 = ACK */
            {
                sprintf(buf, " 0x%02X", (unsigned)addr);
                usart1_puts(buf);
            }
            iic_stop();
        }
        iic_unlock();
    }
    usart1_puts("\r\n");

    /* ---- MPU6050 (WHO_AM_I = 0x75, expect 0x68 / 0x70) ---- */
    if (iic_read_regs(MPU6050_ADDR, 0x75u, &who, 1u) == 0u)
    {
        sprintf(buf, "[MPU6050] WHO_AM_I=0x%02X\r\n", (unsigned)who);
    }
    else
    {
        sprintf(buf, "[MPU6050] no ACK\r\n");
    }
    usart1_puts(buf);

    /* ---- DHT11 on PG9 ---- */
    dht11_init();
    vTaskDelay(pdMS_TO_TICKS(1200u));   /* DHT11 needs ~1 s after power-up */
    rc = dht11_read(dht);
    if (rc == 0)
    {
        sprintf(buf, "[DHT11] humi=%u%% temp=%u.%uC\r\n",
                (unsigned)dht[0], (unsigned)dht[2], (unsigned)dht[3]);
    }
    else
    {
        sprintf(buf, "[DHT11] no response rc=%d\r\n", (int)rc);
    }
    usart1_puts(buf);

    /* ---- ADC: PA5 speed pot + second analog channel ----
       Second channel is fixed to PF7/ADC3_IN5 (on-board light sensor).
       The blue-board external-potentiometer path (PF6/ADC3_IN4) is gone. */
    adc_pot_init();
    mv = adc_pot_read_mv();
    adc_throttle_init();
    raw = adc_throttle_read_raw();
    sprintf(buf, "[ADC] PA5(speed)=%u mV  th_raw=%u\r\n",
            (unsigned)mv, (unsigned)raw);
    usart1_puts(buf);

    /* ---- W25Q128 on SPI1 (expect 0xEF17) ---- */
    w25q128_init();
    id = w25q128_read_id();
    sprintf(buf, "[W25Q128] id=0x%04X\r\n", (unsigned)id);
    usart1_puts(buf);

    /* ---- CAN1: internal loopback proves the controller; diag=5 means the
            bus is stuck dominant, i.e. transceiver missing or shorted.    */
    can_ok = can1_selftest();
    sprintf(buf, "[CAN1] loopback=%u diag=%u (5 = bus stuck dominant)\r\n",
            (unsigned)can_ok, (unsigned)can1_diag());
    usart1_puts(buf);

    /* ---- ESP8266 on USART3 (needs the module plugged in) ---- */
    usart3_init(ESP_AT_BAUD);
    ver[0] = '\0';
    if (esp8266_probe(ver, (uint16_t)sizeof(ver)) != 0u)
    {
        sprintf(buf, "[ESP8266] AT ok: %s\r\n", ver);
    }
    else
    {
        sprintf(buf, "[ESP8266] no AT response\r\n");
    }
    usart1_puts(buf);

    /* Raw byte dump on USART3: tells "0 bytes" (wiring / power / CH_PD)
       apart from "garbage" (wrong baud rate).                          */
    usart3_flush();
    usart3_puts("AT\r\n");
    vTaskDelay(pdMS_TO_TICKS(500u));
    {
        uint16_t n = usart3_rx_pending();
        uint16_t k;
        int16_t  c;

        sprintf(buf, "[ESP8266] raw rx=%u byte(s):", (unsigned)n);
        usart1_puts(buf);
        for (k = 0; (k < n) && (k < 32u); k++)
        {
            c = usart3_getc(0u);
            if (c < 0) break;
            sprintf(buf, " %02X", (unsigned)(uint8_t)c);
            usart1_puts(buf);
        }
        usart1_puts("\r\n");
    }

    usart1_puts("===== PROBE DONE =====\r\n");

    for (;;) { vTaskDelay(pdMS_TO_TICKS(1000u)); }
}
#endif

void rs485_test_run(void)
{
    BaseType_t     ret;
    TaskFunction_t work = (RS485_TEST_ROLE != 0) ? master_task : slave_task;
    char           buf[96];

    usart1_init();                 /* 调试串口 115200 8N1 */

#if RST_BOARD_PROBE
    diag_led_init();
    ret = xTaskCreate((TaskFunction_t)probe_task, "probe", 1024, NULL, 3, NULL);
    configASSERT(ret == pdPASS);
    ret = xTaskCreate((TaskFunction_t)diag_led_task, "rst_led", 128, NULL, 1, NULL);
    configASSERT(ret == pdPASS);
    vTaskStartScheduler();
    for (;;) { }
#else
    rs485_init(RST_BAUD);          /* USART2 + PG8 方向脚 */
    diag_led_init();               /* PF9 诊断灯，不依赖串口 */

#if RST_FORCE_DE
    GPIO_SetBits(GPIOG, GPIO_Pin_8);   /* 定位用：DE 恒高，驱动器常开 */
    usart1_puts("FORCE_DE=1 (PG8 high)\r\n");
#endif

#if RST_FORCE_DI_LOW
    diag_force_di_low();               /* DI(PA2) 恒低 -> 总线持续显性 */
    usart1_puts("FORCE_DI_LOW=1 (PA2 held 0)\r\n");
#endif

    usart1_puts("\r\n===== RS485 收发测试 =====\r\n");
    sprintf(buf, "role=%s baud=%u\r\n",
            (RS485_TEST_ROLE != 0) ? "MASTER" : "SLAVE", (unsigned)RST_BAUD);
    usart1_puts(buf);

    /* 上电时的静态电平：PG8 应为 0（接收），PA3 是收发器 RO 的输出，
       悬空时靠内部上拉为 1。RO 一直为 0 说明收发器没被使能或总线被拉死。 */
    sprintf(buf, "PG8(dir)=%u  PA3(RO)=%u\r\n",
            (unsigned)((GPIOG->IDR & GPIO_Pin_8) ? 1u : 0u),
            (unsigned)((GPIOA->IDR & GPIO_Pin_3) ? 1u : 0u));
    usart1_puts(buf);

    ret = xTaskCreate(work, "rst", 384, NULL, 3, NULL);
    configASSERT(ret == pdPASS);

    ret = xTaskCreate((TaskFunction_t)stat_task, "rst_stat", 256, NULL, 1, NULL);
    configASSERT(ret == pdPASS);

    ret = xTaskCreate((TaskFunction_t)diag_led_task, "rst_led", 128, NULL, 1, NULL);
    configASSERT(ret == pdPASS);

    vTaskStartScheduler();

    for (;;) { }
#endif
}
