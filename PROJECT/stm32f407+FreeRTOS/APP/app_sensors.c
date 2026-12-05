#include "app_sensors.h"
#include "mpu6050.h"
#include "adc_pot.h"
#include "dht11.h"
#include "app_can.h"
#include "app_alarm.h"
#include "sysmon.h"
#include "j1939.h"
#include "oled_ui.h"
#include "esp8266.h"
#include "app_cloud.h"
#include "app_blackbox.h"
#include "FreeRTOS.h"
#include "task.h"

/* DHT11 两次读取之间至少要隔 1 s，所以每 2 s 轮询一次 */
#define APP_DHT_PERIOD_TICKS  100
/* DHT11 上电后需要约 1 s 才稳定：先跳过第一次读取 */
#define APP_DHT_WARMUP_TICKS  50

/* 本板没有冷却液温度传感器：J1939 的冷却液温度是用环境温度
   加上这个偏移量得到的，见 PGN 协议约定 4.1                          */
#define APP_COOLANT_WARMUP_C  40

/* 外部踏板电位器接在 PF6（排针第 33 脚）。现在硬件已经接好，所以使能
   第二路 ADC 通道：每 20 ms 读一次原始值，再按 adc_pot.h 里的
   THROTTLE_RAW_MIN / THROTTLE_RAW_MAX 映射成 0..100 %。如果百分比
   到不了 0..100，就调整这两个常量。                                   */
#define APP_PEDAL_ENABLE      1

static uint8_t s_mpu_ok  = 0;
static uint8_t s_env_fail = 0;   /* DHT11 连续读取失败次数，用于 3 次去抖 */

uint8_t app_sensors_mpu_ok(void)
{
    return s_mpu_ok;
}

static void sensor_task(void *param)
{
    static oled_ui_data_t d;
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
    d.can_online = 0;   /* 由 CAN 任务在 J1939 就绪后置位 */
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
            d.adc_mv    = mv;
            d.speed_kmh = (int16_t)((uint32_t)mv * 120 / 3300);
        }

        sysmon_set_stage(3);            /* 3 = DHT11 单总线 */
        /* 从 DHT11 读环境温湿度，0.5Hz */
        if (tick >= APP_DHT_WARMUP_TICKS &&
            ((tick - APP_DHT_WARMUP_TICKS) % APP_DHT_PERIOD_TICKS) == 0)
        {
            if (dht11_read_th(&t_d10, &humi) == 0)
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

        app_can_counts(&d.can_tx, &d.can_rx);
        d.can_online = app_can_ok();   /* 控制器自检通过 */
        d.net_state  = app_cloud_state();
        d.net_err    = app_cloud_err();
        d.sys_ok   = (uint8_t)(s_mpu_ok && app_can_ok());
        d.can_diag = app_can_diag();

#if APP_PEDAL_ENABLE
        /* 每圈（20 ms）都读油门，不做跨调用滤波 -> 延迟低 */
        d.th_raw       = adc_throttle_read_raw();
        d.throttle_pct = adc_throttle_pct_of(d.th_raw);
#else
        d.th_raw       = 0xFFFFu;   /* 该通道未采样         */
        d.throttle_pct = 0xFFu;     /* 0xFF = 不可用        */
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
        d.alarm_text  = app_alarm_text();

        /* 告警等级变化时记一条黑匣子记录（不阻塞：只入 RAM 队列） */
        if (d.alarm_level != last_alarm)
        {
            app_blackbox_log_alarm(d.alarm_level, app_alarm_bits(),
                                   d.speed_kmh,
                                   (int16_t)(d.temp_d10 / 10 + APP_COOLANT_WARMUP_C),
                                   d.roll_d10, d.pitch_d10);
            last_alarm = d.alarm_level;
        }

        d.uptime_s    = (uint32_t)(xTaskGetTickCount() / configTICK_RATE_HZ);
        d.reset_cause = (uint8_t)sysmon_reset_cause();
        d.reset_task  = sysmon_reset_task();
        sysmon_set_stage(5);            /* 5 = 拷贝界面快照 */
        oled_ui_set_data(&d);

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
    xTaskCreate((TaskFunction_t)sensor_task, "sensor", 384, NULL, 2, NULL);
}
