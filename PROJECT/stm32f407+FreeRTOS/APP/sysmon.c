#include "sysmon.h"
#include "applog.h"
#include "iwdg.h"
#include "usart1.h"
#include "stm32f4xx_rcc.h"
#include "FreeRTOS.h"
#include "task.h"

/* ---------------- 心跳登记 ---------------- */

static volatile uint32_t s_beats[SYSMON_TASK_NUM];

void sysmon_heartbeat(uint8_t id)
{
    if (id < SYSMON_TASK_NUM)
    {
        s_beats[id]++;           /* 32 位对齐读写，单写者，无需临界区 */
    }
}

/* ---------------- 复位原因（备份寄存器 + RCC 标志） ----------------
 *
 * RAM 里的日志在复位后就没了，要查"哪个任务出的问题"，
 * 必须把线索写进备份寄存器：BKP0R = 魔数，BKP1R = 任务名字符串指针。
 * 不能存 flash 里的常量字符串指针，复位后可能失效，OLED 直接乱码。
 */

#define SYSMON_BKP_MAGIC   0x53594Fu     /* "SYO" 的低 24 位 */

static sysmon_reset_t s_reset_cause = SYSMON_RST_POWER;
static const char    *s_reset_task  = 0;
static char           s_reset_name[5];
static uint8_t        s_fault_task  = 0xFFu;   /* 0xFF = 未知/无 */
static uint8_t        s_fault_code  = 0xFFu;   /* applog 错误码 >> 8    */
static uint8_t        s_diag_byte   = 0u;      /* 监控存活探针 */   /* 备份寄存器打包的诊断字节 */

/* 把任务名前 4 个字符打包成 32 位：name[0] 放在最高字节，不足补空格。
 * 不能存指针：FreeRTOS 的任务名在 TCB 里，位于 RAM，复位后失效。 */
static uint32_t bkp_pack_name(const char *name)
{
    uint32_t v = 0;
    uint8_t  i;

    if (name == 0) return 0;
    for (i = 0; i < 4u; i++)
    {
        char c = name[i];
        if (c == 0) c = ' ';
        v = (v << 8) | (uint8_t)c;
    }
    return v;
}

static void bkp_write(uint32_t magic, uint32_t value)
{
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    PWR->CR |= PWR_CR_DBP;           /* 打开备份域写权限 */
    RTC->BKP0R = magic;
    RTC->BKP1R = value;
}

static void bkp_clear(void)
{
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    PWR->CR |= PWR_CR_DBP;
    RTC->BKP0R = 0;
    RTC->BKP1R = 0;
    RTC->BKP2R = 0;
}

/* 把故障身份跨越复位保留下来。RAM 里的日志会随重启消失，所以要把
   饿死 / 栈溢出的任务索引入驻到 BKP2R：高 24 位是魔数 "STV"，
   低字节是任务索引。
   BKP3R/BKP4R 是监控存活探针：上一次运行期间喂了多少次狗（BKP3R），
   以及 monitor_task 是否真的进入过（BKP4R）。启动时把两者读出，
   打包进 s_diag_byte，并放在 VS 帧的 B7 发出去，这样只用串口探针
   就能看到它们。                                                      */
#define SYSMON_BKP2_MAGIC   0x53545600u

static void bkp_raw_write(uint8_t reg_idx, uint32_t value)
{
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    PWR->CR |= PWR_CR_DBP;
    (&RTC->BKP0R)[reg_idx] = value;   /* BKP0R..BKP19R 地址连续 */
}

static void bkp2_write_task(uint32_t idx)
{
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    PWR->CR |= PWR_CR_DBP;
    RTC->BKP2R = SYSMON_BKP2_MAGIC | (idx & 0xFFu);
}

static uint32_t task_index_of(const char *name)
{
    if (name != 0)
    {
        if ((name[0] == 's') && (name[1] == 'e')) return SYSMON_TASK_SENSOR;
        if ((name[0] == 'j') && (name[1] == '1')) return SYSMON_TASK_J1939;
        if ((name[0] == 'c') && (name[1] == 'a')) return SYSMON_TASK_CAN;
        if ((name[0] == 'c') && (name[1] == 'l')) return SYSMON_TASK_CLOUD;
        if ((name[0] == 'o') && (name[1] == 'l')) return SYSMON_TASK_OLED;
    }
    return 0xFFu;
}

static void sysmon_read_reset_cause(void)
{
    const uint32_t b0 = RTC->BKP0R;
    const uint32_t b1 = RTC->BKP1R;
    const uint32_t b2 = RTC->BKP2R;
    const uint32_t b3 = RTC->BKP3R;   /* 上一次运行期间的喂狗次数 */
    const uint32_t b4 = RTC->BKP4R;   /* 监控任务进入标记         */
    const uint32_t b5 = RTC->BKP5R;   /* applog 错误码 >> 8       */

    /* 上一次运行里饿死 / 栈溢出的任务（没记录则为 0xFF） */
    /* 先读复位标志并清掉，这样下次复位时是干净的 */
    const uint8_t wdt  = (RCC_GetFlagStatus(RCC_FLAG_IWDGRST) != RESET);
    const uint8_t soft = (RCC_GetFlagStatus(RCC_FLAG_SFTRST) != RESET);
    RCC_ClearFlag();

    if (((b2 & 0xFFFFFF00u) == SYSMON_BKP2_MAGIC) &&
        ((b2 & 0xFFu) < SYSMON_TASK_NUM))
    {
        s_fault_task = (uint8_t)(b2 & 0xFFu);
    }
    else
    {
        s_fault_task = 0xFFu;
    }

    /* 读完即清：否则上一次运行留下的 "sensor" 会一直被上报，
       掩盖掉下一次复位真正的元凶。                                     */
    bkp_raw_write(2u, 0u);

    /* 打包监控存活探针：bit7 = 是否进入过，bit6..0 = 喂狗次数 */
    s_diag_byte = (uint8_t)((b3 & 0x7Fu) | ((b4 == 0x5Au) ? 0x80u : 0u));

    /* 故障码桥接：0xFF = 无故障，否则是 applog 错误码 >> 8
       （5 = 栈溢出，6 = malloc 失败，4 = 任务饿死）                    */
    s_fault_code = ((b5 >= 1u) && (b5 <= 6u)) ? (uint8_t)b5 : 0xFFu;    /* 读完即清，避免旧记录冒充本次复位 */
    if ((b0 == SYSMON_BKP_MAGIC) && b1 != 0u)
    {
        /* 4 个字节解成任务名；任何一个不是可打印字符就放弃 */
        uint8_t ok = 1;
        uint8_t i;
        for (i = 0; i < 4u; i++)
        {
            char c = (char)((b1 >> (24u - 8u * i)) & 0xFFu);
            if (c < 0x20 || c > 0x7E) { ok = 0; break; }
            s_reset_name[i] = c;
        }
        s_reset_name[4] = 0;

        if (ok)
        {
            /* 去掉尾部的空格 */
            for (i = 4u; i > 0u; i--)
            {
                if (s_reset_name[i - 1u] != ' ') break;
                s_reset_name[i - 1u] = 0;
            }
            s_reset_cause = SYSMON_RST_STACK;
            s_reset_task  = s_reset_name;
        }
        bkp_clear();
    }
    else if (wdt != 0u)
    {
        s_reset_cause = SYSMON_RST_WDT;
    }
    else if (soft != 0u)
    {
        s_reset_cause = SYSMON_RST_SOFT;
    }
    else
    {
        s_reset_cause = SYSMON_RST_POWER;
    }
}

sysmon_reset_t sysmon_reset_cause(void)
{
    return s_reset_cause;
}

const char *sysmon_reset_task(void)
{
    return s_reset_task;
}

/* ---------------- 故障钩子 ---------------- */

void sysmon_fault(uint16_t code, const char *task_name)
{
    applog(code, (task_name != 0) ? task_name : "?");
    bkp_write(SYSMON_BKP_MAGIC, bkp_pack_name(task_name));
    bkp2_write_task(task_index_of(task_name));
    bkp_raw_write(5u, (uint32_t)((code >> 8) & 0xFFu));

    /* PF9 快闪提示，然后原地死等不喂狗 -> 2 s 后 IWDG 复位 */
    RCC->AHB1ENR |= RCC_AHB1Periph_GPIOF;
    for (;;)
    {
        volatile uint32_t d;
        GPIOF->ODR ^= (1u << 9);
        for (d = 0; d < 100000u; d++) { }
    }
}

/* FreeRTOS 钩子：FreeRTOSConfig 里 configCHECK_FOR_STACK_OVERFLOW = 2、
   configUSE_MALLOC_FAILED_HOOK = 1 时由内核调用 */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    (void)xTask;
    sysmon_fault(APPLOG_E_STACK_OVF, pcTaskName);
}

void vApplicationMallocFailedHook(void)
{
    sysmon_fault(APPLOG_E_MALLOC, "heap");
}

/* ---------------- 任务监控 ---------------- */

static const char *const s_task_names[SYSMON_TASK_NUM] =
{
    "sensor", "j1939", "can", "oled_ui", "cloud"
};

static void monitor_task(void *param)
{
    uint32_t last[SYSMON_TASK_NUM] = {0};
    uint8_t  logged = 0;
    uint8_t  i;

    (void)param;

    bkp_raw_write(4u, 0x5Au);            /* 探针：任务函数已进入 */

    /* 启动宽限期。此时每个任务都还在自己的初始化流程里：传感器任务
       可能在 mpu6050_init() 里耗掉好几百毫秒才发出第一次心跳，而那时
       s_beats[] 还是 0——拿它和全 0 的 last[] 比较，第一轮就会把它判成
       饿死，把板子卡进 IWDG 复位循环。所以先用 250 ms 一片、共 1.5 s
       喂狗（超时是 2 s），然后再采集基线。                              */
    for (i = 0; i < 6u; i++)
    {
        iwdg_reload();
        bkp_raw_write(3u, RTC->BKP3R + 1u);
        vTaskDelay(pdMS_TO_TICKS(250));
    }

    for (i = 0; i < SYSMON_TASK_NUM; i++)
    {
        last[i] = s_beats[i];            /* 稳定之后采集基线 */
    }      /* 采集基线，之后开始比较 */

    for (;;)
    {
        uint8_t alive = 1;

        for (i = 0; i < SYSMON_TASK_NUM; i++)
        {
            if (s_beats[i] == last[i])   /* 500 ms 内一次都没动 */
            {
                alive = 0;
            }
            else
            {
                last[i] = s_beats[i];
            }
        }

        if (alive != 0u)
        {
            iwdg_reload();
            bkp_raw_write(3u, RTC->BKP3R + 1u);   /* 探针：喂狗计数 */
            logged = 0;
        }
        else
        {
            if (logged == 0u)            /* 只记录一次，避免刷屏 */
            {
                for (i = 0; i < SYSMON_TASK_NUM; i++)
                {
                    if (s_beats[i] == last[i])
                    {
                        applog(APPLOG_E_WDT_STARVE, s_task_names[i]);
                        bkp2_write_task((uint32_t)i);
                        break;
                    }
                }
                logged = 1;
            }
            /* 继续不喂狗，2 s 后复位，复位原因 = 看门狗 */
        }

        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

uint8_t sysmon_fault_task(void)
{
    return s_fault_task;
}

uint8_t sysmon_diag_byte(void)
{
    return s_diag_byte;
}

static volatile uint8_t s_stage;

void sysmon_set_stage(uint8_t stage)
{
    s_stage = stage;
}

uint8_t sysmon_stage(void)
{
    return s_stage;
}

uint32_t sysmon_beats(uint8_t id)
{
    if (id < SYSMON_TASK_NUM) return s_beats[id];
    return 0u;
}

uint8_t sysmon_fault_code(void)
{
    return s_fault_code;
}

const char *sysmon_task_name(uint8_t id)
{
    if (id < SYSMON_TASK_NUM) return s_task_names[id];
    return "?";
}

void sysmon_start(void)
{
    BaseType_t ret;

    sysmon_read_reset_cause();

    /* 清掉本次运行的存活探针寄存器（值已经被读取消费） */
    bkp_raw_write(3u, 0u);
    bkp_raw_write(4u, 0u);

    iwdg_init(2000u);                    /* 2 s 超时 */

    ret = xTaskCreate((TaskFunction_t)monitor_task,
                (const char    *)"sysmon",
                (uint16_t       )192,
                (void          *)NULL,
                (UBaseType_t    )1,     /* 全系统最低优先级 */
                (TaskHandle_t  *)NULL);
    if (ret != pdPASS)
    {
        bkp_raw_write(4u, 0xEEu);        /* 探针：任务创建失败 */
    }
}
