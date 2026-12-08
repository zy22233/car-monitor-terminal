#include "sysmon.h"
#include "applog.h"
#include "iwdg.h"
#include "usart1.h"
#include "stm32f4xx_rcc.h"
#include "FreeRTOS.h"
#include "task.h"

/* ---------------- �����Ǽ� ---------------- */

static volatile uint32_t s_beats[SYSMON_TASK_NUM];

void sysmon_heartbeat(uint8_t id)
{
    if (id < SYSMON_TASK_NUM)
    {
        s_beats[id]++;           /* 32 λ�����д����д�ߣ������ٽ��� */
    }
}

/* ---------------- ��λԭ�򣨱��ݼĴ��� + RCC ��־�� ----------------
 *
 * RAM �����־�ڸ�λ���û�ˣ�Ҫ��"�ĸ������������"��
 * ���������д�����ݼĴ�����BKP0R = ħ����BKP1R = �������ַ���ָ�롣
 * ���ܴ� flash ��ĳ����ַ���ָ�룬��λ�����ʧЧ��OLED ֱ�����롣
 */

#define SYSMON_BKP_MAGIC   0x53594Fu     /* "SYO" �ĵ� 24 λ */

static sysmon_reset_t s_reset_cause = SYSMON_RST_POWER;
static const char    *s_reset_task  = 0;
static char           s_reset_name[5];
static uint8_t        s_fault_task  = 0xFFu;   /* 0xFF = δ֪/�� */
static uint8_t        s_fault_code  = 0xFFu;   /* applog ������ >> 8    */
static uint8_t        s_diag_byte   = 0u;      /* ��ش��̽�� */   /* ���ݼĴ������������ֽ� */

/* ��������ǰ 4 ���ַ������ 32 λ��name[0] ��������ֽڣ����㲹�ո�
 * ���ܴ�ָ�룺FreeRTOS ���������� TCB �λ�� RAM����λ��ʧЧ�� */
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
    PWR->CR |= PWR_CR_DBP;           /* �򿪱�����дȨ�� */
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

/* �ѹ������ݿ�Խ��λ����������RAM �����־����������ʧ������Ҫ��
   ���� / ջ���������������פ�� BKP2R���� 24 λ��ħ�� "STV"��
   ���ֽ�������������
   BKP3R/BKP4R �Ǽ�ش��̽�룺��һ�������ڼ�ι�˶��ٴι���BKP3R����
   �Լ� monitor_task �Ƿ���Ľ������BKP4R��������ʱ�����߶�����
   ����� s_diag_byte�������� VS ֡�� B7 ����ȥ������ֻ�ô���̽��
   ���ܿ������ǡ�                                                      */
#define SYSMON_BKP2_MAGIC   0x53545600u

static void bkp_raw_write(uint8_t reg_idx, uint32_t value)
{
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    PWR->CR |= PWR_CR_DBP;
    (&RTC->BKP0R)[reg_idx] = value;   /* BKP0R..BKP19R ��ַ���� */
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
    const uint32_t b3 = RTC->BKP3R;   /* ��һ�������ڼ��ι������ */
    const uint32_t b4 = RTC->BKP4R;   /* ������������         */
    const uint32_t b5 = RTC->BKP5R;   /* applog ������ >> 8       */

    /* ��һ����������� / ջ���������û��¼��Ϊ 0xFF�� */
    /* �ȶ���λ��־������������´θ�λʱ�Ǹɾ��� */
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

    /* ���꼴�壺������һ���������µ� "sensor" ��һֱ���ϱ���
       �ڸǵ���һ�θ�λ������Ԫ�ס�                                     */
    bkp_raw_write(2u, 0u);

    /* �����ش��̽�룺bit7 = �Ƿ�������bit6..0 = ι������ */
    s_diag_byte = (uint8_t)((b3 & 0x7Fu) | ((b4 == 0x5Au) ? 0x80u : 0u));

    /* �������Žӣ�0xFF = �޹��ϣ������� applog ������ >> 8
       ��5 = ջ�����6 = malloc ʧ�ܣ�4 = ���������                    */
    s_fault_code = ((b5 >= 1u) && (b5 <= 6u)) ? (uint8_t)b5 : 0xFFu;    /* ���꼴�壬����ɼ�¼ð�䱾�θ�λ */
    if ((b0 == SYSMON_BKP_MAGIC) && b1 != 0u)
    {
        /* 4 ���ֽڽ�����������κ�һ�����ǿɴ�ӡ�ַ��ͷ��� */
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
            /* ȥ��β���Ŀո� */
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

/* ---------------- ���Ϲ��� ---------------- */

void sysmon_fault(uint16_t code, const char *task_name)
{
    applog(code, (task_name != 0) ? task_name : "?");
    bkp_write(SYSMON_BKP_MAGIC, bkp_pack_name(task_name));
    bkp2_write_task(task_index_of(task_name));
    bkp_raw_write(5u, (uint32_t)((code >> 8) & 0xFFu));

    /* PF9 ������ʾ��Ȼ��ԭ�����Ȳ�ι�� -> 2 s �� IWDG ��λ */
    RCC->AHB1ENR |= RCC_AHB1Periph_GPIOF;
    for (;;)
    {
        volatile uint32_t d;
        GPIOF->ODR ^= (1u << 9);
        for (d = 0; d < 100000u; d++) { }
    }
}

/* FreeRTOS ���ӣ�FreeRTOSConfig �� configCHECK_FOR_STACK_OVERFLOW = 2��
   configUSE_MALLOC_FAILED_HOOK = 1 ʱ���ں˵��� */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    (void)xTask;
    sysmon_fault(APPLOG_E_STACK_OVF, pcTaskName);
}

void vApplicationMallocFailedHook(void)
{
    sysmon_fault(APPLOG_E_MALLOC, "heap");
}

/* ---------------- ������ ---------------- */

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

    bkp_raw_write(4u, 0x5Au);            /* ̽�룺�������ѽ��� */

    /* ���������ڡ���ʱÿ�����񶼻����Լ��ĳ�ʼ�����������������
       ������ mpu6050_init() ��ĵ��ü��ٺ���ŷ�����һ������������ʱ
       s_beats[] ���� 0����������ȫ 0 �� last[] �Ƚϣ���һ�־ͻ�����г�
       �������Ѱ��ӿ��� IWDG ��λѭ������������ 250 ms һƬ���� 1.5 s
       ι������ʱ�� 2 s����Ȼ���ٲɼ����ߡ�                              */
    for (i = 0; i < 6u; i++)
    {
        iwdg_reload();
        bkp_raw_write(3u, RTC->BKP3R + 1u);
        vTaskDelay(pdMS_TO_TICKS(250));
    }

    for (i = 0; i < SYSMON_TASK_NUM; i++)
    {
        last[i] = s_beats[i];            /* �ȶ�֮��ɼ����� */
    }      /* �ɼ����ߣ�֮��ʼ�Ƚ� */

    for (;;)
    {
        uint8_t alive = 1;

        for (i = 0; i < SYSMON_TASK_NUM; i++)
        {
            if (i == SYSMON_TASK_OLED) continue;   /* display task removed, slot kept for diag bits */
            if (s_beats[i] == last[i])   /* 500 ms ��һ�ζ�û�� */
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
            bkp_raw_write(3u, RTC->BKP3R + 1u);   /* ̽�룺ι������ */
            logged = 0;
        }
        else
        {
            if (logged == 0u)            /* ֻ��¼һ�Σ�����ˢ�� */
            {
                for (i = 0; i < SYSMON_TASK_NUM; i++)
                {
                    if (i == SYSMON_TASK_OLED) continue;   /* display task removed, slot kept for diag bits */
                    if (s_beats[i] == last[i])
                    {
                        applog(APPLOG_E_WDT_STARVE, s_task_names[i]);
                        bkp2_write_task((uint32_t)i);
                        break;
                    }
                }
                logged = 1;
            }
            /* ������ι����2 s ��λ����λԭ�� = ���Ź� */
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

    /* ����������еĴ��̽��Ĵ�����ֵ�Ѿ�����ȡ���ѣ� */
    bkp_raw_write(3u, 0u);
    bkp_raw_write(4u, 0u);

    iwdg_init(2000u);                    /* 2 s ��ʱ */

    ret = xTaskCreate((TaskFunction_t)monitor_task,
                (const char    *)"sysmon",
                (uint16_t       )192,
                (void          *)NULL,
                (UBaseType_t    )1,     /* ȫϵͳ������ȼ� */
                (TaskHandle_t  *)NULL);
    if (ret != pdPASS)
    {
        bkp_raw_write(4u, 0xEEu);        /* ̽�룺���񴴽�ʧ�� */
    }
}
