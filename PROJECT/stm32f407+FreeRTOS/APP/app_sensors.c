#include "app_sensors.h"
#include "mpu6050.h"
#include "adc_pot.h"
#include "board_port.h"
#include "dht11.h"
#include "app_can.h"
#include "app_alarm.h"
#include "sysmon.h"
#include "j1939.h"
#include "esp8266.h"
#include "app_cloud.h"
#include "app_blackbox.h"
#include "usart1.h"
#include "delay.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>

/* DHT11 两次读取之间至少要隔 1 s，所以每 2 s 轮询一次 */
#define APP_DHT_PERIOD_TICKS  100
/* DHT11 上电后需要约 1 s 才稳定：先跳过第一次读取 */
#define APP_DHT_WARMUP_TICKS  50

/* 本板没有冷却液温度传感器：J1939 的冷却液温度是用环境温度
   加上这个偏移量得到的，见 PGN 协议约定 4.1                          */
#define APP_COOLANT_WARMUP_C  40

/* Second analog channel is fixed to PF7 / ADC3_IN5 (on-board light sensor LS1)
   on the yellow board. Read raw every 20 ms, map to 0..100 % with
   THROTTLE_RAW_MIN / MAX from adc_pot.h. Use the $ADC command to see the
   real min/max, then re-calibrate.                                     */
#define APP_PEDAL_ENABLE      1

static uint8_t s_mpu_ok  = 0;
static uint8_t s_env_fail = 0;   /* DHT11 连续读取失败次数，用于 3 次去抖 */
/* DHT11 稳定性诊断：s_dht_hist 记录最近 16 次读取结果（bit0 = 最新，
   1 = 成功），s_dht_rc 是最近一次返回码。用 $ENV 打印，
   判断是"完全无应答"还是"偶发成功、供电/时序边缘"。           */
static uint16_t s_dht_hist  = 0;
static int8_t   s_dht_rc    = 0;

static uint8_t dht_hist_ones(uint16_t v)
{
    uint8_t n = 0;
    uint8_t i;

    for (i = 0; i < 16; i++)
    {
        if ((v & (uint16_t)(1u << i)) != 0u) n++;
    }
    return n;
}

/* $ADC：打印两路 ADC 的原始值，用来标定 THROTTLE_RAW_MIN/MAX
   $ENV：单次读 DHT11，打印返回码和 5 个原始字节，用来定位读不到的原因
        （返回码含义见 dht11.c：-1 无响应 / -2 -3 应答时序 / -6 校验错）
   注意：这里跑在 CAN 任务上下文，不能阻塞超过 500 ms（sysmon 会判饿死），
   所以 $ENV 只读一次（约 25 ms），不做 1 s 间隔的多次重试。        */
static void sensors_console(const char *line, uint8_t len)
{
    char buf[96];

    if (len < 4u) return;

    if ((line[0] == '$') && (line[1] == 'E') && (line[2] == 'N') &&
        (line[3] == 'V'))
    {
        uint8_t b[5];
        int8_t  rc;

        b[0] = 0u; b[1] = 0u; b[2] = 0u; b[3] = 0u; b[4] = 0u;
        rc = dht11_read(b);
        sprintf(buf, "#ENV rc=%d raw=%02X %02X %02X %02X %02X\r\n",
                (int)rc, b[0], b[1], b[2], b[3], b[4]);
        usart1_puts(buf);
        /* 最近 16 次周期性读取的成功率（sensor_task 每 2 s 读一次） */
        sprintf(buf, "#ENV hist=%04X ok=%u/16 last_rc=%d env_fail=%u\r\n",
                (unsigned)s_dht_hist, (unsigned)dht_hist_ones(s_dht_hist),
                (int)s_dht_rc, (unsigned)s_env_fail);
        usart1_puts(buf);
        return;
    }

    if ((len >= 5u) && (line[0] == '$') && (line[1] == 'W') &&
        (line[2] == 'I') && (line[3] == 'R') && (line[4] == 'E'))
    {
        uint8_t s70, s200, s480;

        /* 1-Wire reset: pull low 480 us, release, then sample the bus.
           DS18B20 answers with a presence pulse 15..60 us after release.  */
        taskENTER_CRITICAL();
        GPIOG->MODER = (GPIOG->MODER & ~(3u << 18)) | (1u << 18);  /* output */
        GPIOG->ODR  &= ~(1u << 9);
        taskEXIT_CRITICAL();
        delay_us(480u);

        taskENTER_CRITICAL();
        GPIOG->MODER &= ~(3u << 18);                               /* input  */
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

    if ((line[0] == '$') && (line[1] == 'P') && (line[2] == 'I') &&
        (line[3] == 'N'))
    {
        /* PG9 引脚体检：证明软件层面配置是否正确
           moder: 0=输入 1=输出 2=复用 3=模拟
           pupdr: 0=无 1=上拉 2=下拉
           idr  : 空闲电平，有 10K 上拉时正常为 1                 */
        sprintf(buf, "#PIN gpioG_clk=%u moder=%u pupdr=%u odr=%u idr=%u\r\n",
                (unsigned)((RCC->AHB1ENR & RCC_AHB1ENR_GPIOGEN) ? 1u : 0u),
                (unsigned)((GPIOG->MODER  >> 18) & 3u),
                (unsigned)((GPIOG->PUPDR  >> 18) & 3u),
                (unsigned)((GPIOG->ODR    >>  9) & 1u),
                (unsigned)((GPIOG->IDR    >>  9) & 1u));
        usart1_puts(buf);
        return;
    }

    if ((line[0] != '$') || (line[1] != 'A') || (line[2] != 'D') ||
        (line[3] != 'C')) return;

    sprintf(buf, "#ADC pa5=%u mV  th_raw=%u  th_pct=%u  inv=%u min=%u max=%u\r\n",
            (unsigned)adc_pot_read_mv(),
            (unsigned)adc_throttle_read_raw(),
            (unsigned)adc_throttle_read_pct(),
            (unsigned)THROTTLE_INVERT,
            (unsigned)THROTTLE_RAW_MIN,
            (unsigned)THROTTLE_RAW_MAX);
    usart1_puts(buf);
}

uint8_t app_sensors_mpu_ok(void)
{
    return s_mpu_ok;
}

/* Sensor task snapshot. The on-board OLED was removed (display moved to the
   sub-board LCD), so only fields still consumed by J1939 / alarm / blackbox
   are kept here.                                                       */
typedef struct
{
    int16_t  speed_kmh;
    uint8_t  throttle_pct;
    int16_t  roll_d10;
    int16_t  pitch_d10;
    int16_t  temp_d10;
    uint8_t  humi_pct;
    uint8_t  env_ok;
    uint8_t  alarm_level;
} sensor_snap_t;

static void sensor_task(void *param)
{
    static sensor_snap_t d;
    static j1939_input_t  j;
    app_alarm_input_t     ai;
    int16_t roll = 0, pitch = 0;
    uint16_t tick = 0;
    uint16_t mv;
    int16_t  t_d10;
    uint8_t  humi;
    uint8_t  last_alarm;
    TickType_t last = 0, now;
    uint16_t dt;

    (void)param;

    s_mpu_ok = (mpu6050_init() == 0);
    adc_pot_init();
    adc_throttle_init();
    dht11_init();
    last_alarm = 0u;
    last = xTaskGetTickCount();

    for (;;)
    {
        sysmon_heartbeat(SYSMON_TASK_SENSOR);
        sysmon_set_stage(1);            /* 1 = 姿态 / MPU6050 */

        /* 50Hz 更新姿态 */
        if (s_mpu_ok)
        {
            now = xTaskGetTickCount();
            dt  = (uint16_t)((now - last) * portTICK_PERIOD_MS);
            last = now;
            if (dt < 5)   dt = 5;
            if (dt > 100) dt = 100;
            mpu6050_update(dt, &roll, &pitch);
            d.roll_d10  = roll;
            d.pitch_d10 = pitch;
        }

        sysmon_set_stage(2);            /* 2 = 电位器 ADC */
        /* 电位器 -> mV 与模拟车速，5Hz */
        if ((tick % 5) == 0)
        {
            mv = adc_pot_read_mv();
            d.speed_kmh = (int16_t)((uint32_t)mv * 120 / 3300);
        }

        sysmon_set_stage(3);            /* 3 = DHT11 单总线 */
        /* 从 DHT11 读环境温湿度，0.5Hz */
        if (tick >= APP_DHT_WARMUP_TICKS &&
            ((tick - APP_DHT_WARMUP_TICKS) % APP_DHT_PERIOD_TICKS) == 0)
        {
            s_dht_rc = dht11_read_th(&t_d10, &humi);
            s_dht_hist = (uint16_t)((s_dht_hist << 1) |
                                    ((s_dht_rc == 0) ? 1u : 0u));
            if (s_dht_rc == 0)
            {
                d.temp_d10 = t_d10;
                d.humi_pct = humi;
                s_env_fail = 0;
                d.env_ok   = 1;
            }
            else
            {
                /* 单次读失败很常见（尤其上电/断线时），连续 3 次
                   （约 6 秒）失败才判定传感器掉线，避免误报。 */
                if (s_env_fail < 3) s_env_fail++;
                if (s_env_fail >= 3) d.env_ok = 0;
            }
        }

#if APP_PEDAL_ENABLE
        /* Read the light sensor every cycle (20 ms) for low latency */
        d.throttle_pct = adc_throttle_pct_of(adc_throttle_read_raw());
#else
        d.throttle_pct = 0xFFu;     /* 0xFF = not available */
#endif

        /* ---- 告警判断，交给 app_alarm 模块统一处理 ----
         * 这里只把最近一帧的数据传进去；
         * 阈值和等级显示逻辑都在 APP/app_alarm.c 里，
         * 以后加规则只需改那个文件。
         */
        sysmon_set_stage(4);            /* 4 = 告警判断 */
        ai.speed_kmh = d.speed_kmh;
        ai.coolant_c = (int16_t)(d.temp_d10 / 10 + APP_COOLANT_WARMUP_C);
        ai.roll_d10  = roll;
        ai.mpu_ok    = s_mpu_ok;
        /* 上电还没读到时 s_env_fail = 0，先当正常；
           连续 3 次读失败才报湿度故障 */
        ai.env_ok    = (s_env_fail < 3u) ? 1u : 0u;
        app_alarm_update(&ai);

        d.alarm_level = app_alarm_level();

        /* 告警等级变化时记一条黑匣子记录（不阻塞：只入 RAM 队列） */
        if (d.alarm_level != last_alarm)
        {
            app_blackbox_log_alarm(d.alarm_level, app_alarm_bits(),
                                   d.speed_kmh,
                                   (int16_t)(d.temp_d10 / 10 + APP_COOLANT_WARMUP_C),
                                   d.roll_d10, d.pitch_d10);
            last_alarm = d.alarm_level;
        }

        sysmon_set_stage(5);            /* 5 = snapshot done */

        /* 把同一份快照交给 J1939 广播 */
        j.speed_x256   = (uint16_t)((uint16_t)d.speed_kmh * 256u);
        j.pedal_pct    = (d.throttle_pct > 100u) ? 0xFFu : d.throttle_pct;
        j.coolant_c    = (int16_t)(d.temp_d10 / 10 + APP_COOLANT_WARMUP_C);
        j.ambient_c    = (int16_t)(d.temp_d10 / 10);
        j.humidity_pct = d.humi_pct;
        j.roll_d10     = d.roll_d10;
        j.pitch_d10    = d.pitch_d10;
        j.yaw_d10      = s_mpu_ok ? mpu6050_yaw_rate_d10() : 0;
        j.alarm_level  = d.alarm_level;
        j.env_ok       = d.env_ok;
        j.valid        = 1;

        j.status_bits  = 0;
        if (s_mpu_ok)      j.status_bits |= 0x01u;   /* IMU 在线          */
        if (d.env_ok)      j.status_bits |= 0x02u;   /* DHT11 在线        */
        if (app_can_ok())  j.status_bits |= 0x04u;   /* CAN 总线在线      */
        j.status_bits |= 0x20u;                      /* 数据有效          */
        if (esp8266_module_ok()) j.status_bits |= 0x80u;  /* ESP 已应答 AT */
        if (app_cloud_ok())      j.status_bits |= 0x40u;  /* MQTT 已连接  */

        sysmon_set_stage(6);            /* 6 = J1939 快照 */
        j1939_set_input(&j);

        sysmon_set_stage(7);            /* 7 = 休眠，本圈结束 */
        tick++;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

void app_sensors_start(void)
{
    /* 和其他任务一样保持优先级 2。提到 3 看似无害，却会让 DHT 读取
       排到 I2C 互斥量持有者前面：峰值电流和调度时序不值得冒这个风险，
       而且 20-40 us 的应答窗口已经由 dht11_read 里的临界区保护了。 */
    usart1_add_cmd_hook(sensors_console);
    xTaskCreate((TaskFunction_t)sensor_task, "sensor", 384, NULL, 2, NULL);
}
