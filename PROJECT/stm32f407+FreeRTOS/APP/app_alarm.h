#ifndef _APP_ALARM_H
#define _APP_ALARM_H

#include <stdint.h>

/* ============================================================
 * �澯ģ�飨���߼������� GPIO��
 *
 * ������ app_sensors ÿ 20 ms ������һ֡���ݣ�
 *   1. app_sensors ÿ 20 ms ����һ��
 *   2. ����һ֡���� app_alarm_update() �ж�
 *   3. ����ȼ� + ���� + λͼ��������ʹ�ã�
 *        - OLED �澯ҳ����ʾ app_alarm_text()
 *        - LED ָʾ���� app_alarm_active() �л���˸
 *        - J1939 65280��app_alarm_level() ������λ��
 *
 * ע�⣺��ģ�鲻�����κ�Ӳ�������������� PC �ϵ�������
 *       ���ԣ�tests/test_alarm.c����
 * ============================================================ */

/* �澯�ȼ����� J1939 65280 B7 �ĵ���λһ�� */
#define ALARM_NONE      0u   /* ���� */
#define ALARM_NOTICE    1u   /* ע�⣺��ʾһ�� */
#define ALARM_WARN      2u   /* ���棺��Ҫ���� */

/* �澯λͼ��ÿһλ��¼һ�ִ����Ĺ��� */
#define ALARM_BIT_SPEED     0x0001u
#define ALARM_BIT_COOLANT   0x0002u
#define ALARM_BIT_ROLL      0x0004u
#define ALARM_BIT_IMU       0x0008u
#define ALARM_BIT_ENV       0x0010u

/* ---------------- ��ֵ��ز� ----------------
 * ÿ��������������ֵ��*_NOTICE ��"��ʼ��"��*_CLEAR ��"�ָ�"��
 * ����֮��Ĳ�ֵ���ǻز��ֹ��ֵ�������¸澯������
 * ����ֵֻ��Ҫ����������֣��߼��� app_alarm.c��
 */
#define ALARM_SPEED_NOTICE_KMH   90
#define ALARM_SPEED_WARN_KMH    110
#define ALARM_SPEED_CLEAR_KMH    85

#define ALARM_COOLANT_NOTICE_C   95   /* ��ȴҺ�¶� = �����¶� + 40 */
#define ALARM_COOLANT_CLEAR_C    90

#define ALARM_ROLL_NOTICE_D10   300   /* 30.0 �� */
#define ALARM_ROLL_CLEAR_D10    250   /* 25.0 �� */

/* �ж�һ����Ҫ�����룬�� app_sensors ��� */
typedef struct
{
    int16_t speed_kmh;    /* ģ�⳵�٣����� PA5 ��λ�� */
    int16_t coolant_c;    /* ��ȴҺ�¶� = �����¶� + 40 */
    int16_t roll_d10;     /* ����ǣ���λ 0.1 �� */
    uint8_t mpu_ok;       /* 1 = IMU ���� */
    uint8_t env_ok;       /* 1 = ��ʪ������ */
} app_alarm_input_t;

void        app_alarm_init(void);
void        app_alarm_update(const app_alarm_input_t *in);

uint8_t     app_alarm_level(void);    /* 0 / 1 / 2 */
const char *app_alarm_text(void);     /* UTF-8 ���֣�ֱ�Ӹ� OLED */
uint16_t    app_alarm_bits(void);     /* ��ǰ��������Щ�澯 */
uint8_t     app_alarm_active(void);   /* 1 = ��ǰ������һ���澯 */

/* ---- ��������ֵ��G8 �ƶ����У� ---------------------------------
 * ���ƶ��������ɣ��ɴ���������ʹ�á��� <= 0 ��ֵ��ʾ���ֵ�ǰ���ã�
 * ������Χ��ֵ�ᱻǯλ��
 *   speed��notice = 1 ����ֵ��warn = 2 ����ֵ
 *   coolant����λ���϶ȣ�roll����λ�ȣ������ڲ��ỻ��� 0.1 �ȣ�
 */
void    app_alarm_set_speed(int16_t notice_kmh, int16_t warn_kmh);
void    app_alarm_set_coolant(int16_t notice_c);
void    app_alarm_set_roll(int16_t notice_deg);

int16_t app_alarm_speed_notice(void);
int16_t app_alarm_speed_warn(void);
int16_t app_alarm_coolant_notice(void);
int16_t app_alarm_roll_notice(void);

#endif
