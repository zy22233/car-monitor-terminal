#include "app_alarm.h"

/* ���ļ�ֻ���澯�жϣ����� GPIO����������ʱ������
 * ���������ڵ����ϵ����������в��ԣ�tests/test_alarm.c����
 */

/* ------------------------------------------------------------
 * ��������ͳһд�� UTF-8 ��ʮ������ת�壨\xNN����
 * ��ΪԴ�ļ��� GBK��ֱ��д���Ļᱻ ARMCC �� GBK ���ͣ�
 * �� OLED �ֿ��ǰ� UTF-8 �ŵġ�ת��д�����ļ������޹ء�
 * ��Щ����ֱ����ʾ�� OLED �澯ҳ�ϣ����Ⱦ����̡�
 * ------------------------------------------------------------ */
#define TXT_NONE      "\xE6\xAD\xA3\xE5\xB8\xB8"                          /* ����     */
#define TXT_SPEED     "\xE8\xB6\x85\xE9\x80\x9F"                          /* ����     */
#define TXT_SPEED_W   "\xE8\xB6\x85\xE9\x80\x9F\xE6\x8A\xA5\xE8\xAD\xA6"  /* ���ٱ��� */
#define TXT_COOLANT   "\xE6\xB0\xB4\xE6\xB8\xA9\xE8\xB6\x85\xE9\x99\x90"  /* ˮ�³��� */
#define TXT_ROLL      "\xE4\xBE\xA7\xE5\x80\xBE\xE8\xB6\x85\xE9\x99\x90"  /* ���㳬�� */
#define TXT_IMU       "\xE5\xA7\xBF\xE6\x80\x81\xE6\x95\x85\xE9\x9A\x9C"  /* ��̬���� */
#define TXT_ENV       "\xE6\xB9\xBF\xE5\xBA\xA6\xE6\x95\x85\xE9\x9A\x9C"  /* ʪ�ȹ��� */
/* ÿ�������ס�Լ���״̬������ʵ��"�ز�"����ֹ����ֵ���������� */
static uint8_t s_speed_state;    /* ���٣�0 ���� / 1 ��ʾ / 2 ���� */
static uint8_t s_coolant_on;     /* ˮ�£�1 = ���ڱ��� */
static uint8_t s_roll_on;        /* ���㣺1 = ���ڱ��� */
/* ��������Ľ�� */
static uint8_t     s_level = ALARM_NONE;
static const char *s_text  = TXT_NONE;
static uint16_t    s_bits;

/* ��������ֵ��G8�������ƶ�����д�롢�����������ȡ��Cortex-M4 ��
   16 λ����Ķ�д��ԭ�Ӳ���������ֻ�� volatile �͹��ˡ�            */
static volatile int16_t s_spd_notice  = ALARM_SPEED_NOTICE_KMH;
static volatile int16_t s_spd_warn    = ALARM_SPEED_WARN_KMH;
static volatile int16_t s_clt_notice  = ALARM_COOLANT_NOTICE_C;
static volatile int16_t s_roll_notice = ALARM_ROLL_NOTICE_D10;

/* �ز���ȣ������ֵ = ������ֵ - �ز� */
#define ALARM_SPD_HYST_KMH   5
#define ALARM_CLT_HYST_C     5
#define ALARM_ROLL_HYST_D10  50
/* �ϵ�ʱ�Ȱ�״̬���㣬������ž�ֵ���� */
void app_alarm_init(void)
{
    s_speed_state = 0;
    s_coolant_on  = 0;
    s_roll_on     = 0;
    s_level       = ALARM_NONE;
    s_text        = TXT_NONE;
    s_bits        = 0;
}
/* ÿ 20 ms �� app_sensors ����һ�Σ���һ�������ж� */
void app_alarm_update(const app_alarm_input_t *in)
{
    uint8_t     level;
    const char *text;
    uint16_t    bits;

    if (in == 0)
    {
        return;
    }
    /* �ȼ���������ÿ�������ٰ��Լ�������ȥ"����" */
    level = ALARM_NONE;
    text  = TXT_NONE;
    bits  = 0;
    /* ================= ���� 1������ =================
     * 110 km/h ���� -> 2 ������
     *  90 km/h ���� -> 1 ����ʾ
     *  85 km/h ���� -> �����90 �� 85 ֮���ǻز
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
    /* ================= ���� 2��ˮ�� =================
     * ����û��ˮ�´�������65262 ������"�����¶� + 40"��ģ��ֵ��
     * �����¶Ⱥ��ѳ��� 55 �ȣ���������������Ҫ������ʾ��
     * ��ֵ����ʵ������ȴҺ�����߼�����һ�¡�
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
        if (level < ALARM_NOTICE)        /* ��Ҫ���Ǹ��߼���ĸ澯 */
        {
            level = ALARM_NOTICE;
            text  = TXT_COOLANT;
        }
    }
    /* ================= ���� 3������ =================
     * ���� 30 �ȱ��������䵽 25 �����ڲ������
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
    /* ================= ���� 4������������ =================
     * ���������߱�"���ݳ���"�����أ����Է�������жϣ�
     * IMU ����ֱ�Ӷ� 2 ������ʪ�ȵ��߶� 1 ����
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
    /* ���������� LED / OLED / J1939 ��ȡ */
    s_level = level;
    s_text  = text;
    s_bits  = bits;
    /* ������/��ʾ���������ﴦ����ͳһ�ŵ� main.c �� LED �����
     * LED ����͸澯�ж�ʹ��ͬһ��״̬��app_alarm_active����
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
    // ֻҪ��һ������������Ϊ��"�б���"
    return (s_level != ALARM_NONE) ? 1u : 0u;
}

/* ---------------- ��������ֵ���ýӿڣ�G8�� ---------------- */

void app_alarm_set_speed(int16_t notice_kmh, int16_t warn_kmh)
{
    if ((notice_kmh >= 5) && (notice_kmh <= 220))  s_spd_notice = notice_kmh;
    if ((warn_kmh >= 10) && (warn_kmh <= 240))     s_spd_warn   = warn_kmh;

    /* ��֤������ֵ�Ĵ�С˳���� {"spd_warn":70} ����ֻ��������ֵ��
       ������Զ�����ʾ��ֵ���� 60                                   */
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
