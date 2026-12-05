#include "oled_ui.h"
#include "sysmon.h"
#include "oled.h"
#include "key_scan.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>
#include <string.h>

/* ======================= 标签（中文/英文可切换） ======================= */
#if OLED_UI_USE_CN
  #define L_SPEED    "\xE8\xBD\xA6\xE9\x80\x9F"
  #define L_THROTTLE "\xE8\xB8\x8F\xE6\x9D\xBF"
  #define L_ROLL     "\xE4\xBE\xA7\xE5\x80\xBE"
  #define L_PITCH    "\xE4\xBF\xAF\xE4\xBB\xB0"
  #define L_TEMP     "\xE6\xB8\xA9\xE5\xBA\xA6"
  #define L_HUMI     "\xE6\xB9\xBF\xE5\xBA\xA6"
  #define L_VOLT     "\xE7\x94\xB5\xE5\x8E\x8B"
  #define L_ADC      "\xE6\xA8\xA1\xE6\x8B\x9F"
  #define L_SYS      "\xE7\xB3\xBB\xE7\xBB\x9F"
  #define L_NET      "\xE7\xBD\x91\xE7\xBB\x9C"
  #define L_CANIO    "\xE6\x94\xB6\xE5\x8F\x91"
  #define L_UPTIME   "\xE8\xBF\x90\xE8\xA1\x8C"
  #define L_ALARM    "\xE6\x8A\xA5\xE8\xAD\xA6"
  #define L_ONLINE   "\xE5\x9C\xA8\xE7\xBA\xBF"
  #define L_NOSIG    "\xE6\x97\xA0\xE4\xBF\xA1\xE5\x8F\xB7"
  #define L_LINK     "\xE8\xBF\x9E\xE6\x8E\xA5"
  #define L_NONE     "\xE6\x97\xA0"
  #define L_OK       "\xE6\xAD\xA3\xE5\xB8\xB8"
  #define L_MUTE     "\x4B\x45\x59\x30\x20\xE6\xB6\x88\xE9\x9F\xB3"
  #define L_FAULT    "\xE6\x95\x85\xE9\x9A\x9C"
#else
  #define L_SPEED    "SPD"
  #define L_THROTTLE "APP"
  #define L_ROLL     "ROLL"
  #define L_PITCH    "PTCH"
  #define L_TEMP     "TEMP"
  #define L_HUMI     "HUM"
  #define L_VOLT     "VOLT"
  #define L_ADC      "ADC"
  #define L_SYS      "SYS"
  #define L_NET      "NET"
  #define L_CANIO    "TX/RX"
  #define L_UPTIME   "TIME"
  #define L_ALARM    "ALARM"
  #define L_ONLINE   "ON"
  #define L_NOSIG    "NO SIG"
  #define L_LINK     "LINK"
  #define L_NONE     "--"
  #define L_OK       "OK"
  #define L_MUTE     "KEY0 MUTE"
  #define L_FAULT    "FAULT"
#endif

/* ============================== 参数 ============================== */
#define UI_TICK_MS        20
#define UI_REFRESH_MS     200

#define UI_LABEL_X        0
#define UI_VALUE_X        40
#define UI_ROW_DY         16

/* ============================== 状态 ============================== */
static oled_ui_data_t  s_data;
static uint8_t         s_page     = UI_PAGE_VEHICLE;
static uint8_t         s_silenced = 0;
static volatile uint8_t s_dirty   = 1;
static uint8_t         s_force    = 0;    /* key event: render right now */

/* ============================ 绘制 ============================ */
/* 画页指示器：当前页显示一个小方块 */
static void ui_draw_page_indicator(uint8_t page)
{
    uint8_t i;
    for (i = 0; i < UI_PAGE_NUM; i++)
    {
        if (i == page) oled_draw_rect((uint8_t)(112 + i * 6), 60, 4, 3, 1);
    }
}

static void ui_format_angle(char *buf, int16_t d10)
{
    int16_t v = d10;
    if (v < 0) { v = (int16_t)(-v); sprintf(buf, "-%d.%d", v / 10, v % 10); }
    else       { sprintf(buf, "+%d.%d", v / 10, v % 10); }
}

static void ui_format_uptime(char *buf, uint32_t sec)
{
    uint32_t h = sec / 3600;
    uint32_t m = (sec % 3600) / 60;
    uint32_t s = sec % 60;
    sprintf(buf, "%02u:%02u:%02u", (unsigned)h, (unsigned)m, (unsigned)s);
}

static void ui_draw_page_vehicle(const oled_ui_data_t *d)
{
    char v[24];

    oled_draw_text(UI_LABEL_X, 0 * UI_ROW_DY, L_SPEED);
    sprintf(v, "%3d km/h", d->speed_kmh);
    oled_draw_text(UI_VALUE_X, 0 * UI_ROW_DY, v);

    oled_draw_text(UI_LABEL_X, 1 * UI_ROW_DY, L_THROTTLE);
    if (d->throttle_pct > 100u) strcpy(v, "--");   /* 0xFF = 踏板未接入 */
    else                        sprintf(v, "%3d %%", d->throttle_pct);
    oled_draw_text(UI_VALUE_X, 1 * UI_ROW_DY, v);

    oled_draw_text(UI_LABEL_X, 2 * UI_ROW_DY, L_ROLL);
    ui_format_angle(v, d->roll_d10);
    oled_draw_text(UI_VALUE_X, 2 * UI_ROW_DY, v);

    oled_draw_text(UI_LABEL_X, 3 * UI_ROW_DY, L_PITCH);
    ui_format_angle(v, d->pitch_d10);
    oled_draw_text(UI_VALUE_X, 3 * UI_ROW_DY, v);
}

static void ui_draw_page_env(const oled_ui_data_t *d)
{
    char v[24];

    oled_draw_text(UI_LABEL_X, 0 * UI_ROW_DY, L_TEMP);
    if (d->env_ok) sprintf(v, "%d.%d C", d->temp_d10 / 10, d->temp_d10 % 10);
    else           sprintf(v, "--");
    oled_draw_text(UI_VALUE_X, 0 * UI_ROW_DY, v);

    oled_draw_text(UI_LABEL_X, 1 * UI_ROW_DY, L_HUMI);
    if (d->env_ok) sprintf(v, "%d %%", d->humi_pct);
    else           sprintf(v, "--");
    oled_draw_text(UI_VALUE_X, 1 * UI_ROW_DY, v);

    oled_draw_text(UI_LABEL_X, 2 * UI_ROW_DY, L_VOLT);
    sprintf(v, "%d.%02d V", d->adc_mv / 1000, (d->adc_mv % 1000) / 10);
    oled_draw_text(UI_VALUE_X, 2 * UI_ROW_DY, v);

#if UI_DEBUG_PEDAL
    /* 标定用：显示踏板原始 ADC 和映射后的百分比 */
    oled_draw_text(UI_LABEL_X, 3 * UI_ROW_DY, "TH");
    if (d->th_raw == 0xFFFFu)
    {
        strcpy(v, "--");
    }
    else
    {
        sprintf(v, "%4u/%3u%%", (unsigned)d->th_raw, (unsigned)d->throttle_pct);
    }
    oled_draw_text(UI_VALUE_X, 3 * UI_ROW_DY, v);
#elif UI_DEBUG_RAW
    oled_draw_text(UI_LABEL_X, 3 * UI_ROW_DY, "CAN");
    sprintf(v, "%4u", (unsigned)d->can_diag);
    oled_draw_text(UI_VALUE_X, 3 * UI_ROW_DY, v);
#else
    oled_draw_text(UI_LABEL_X, 3 * UI_ROW_DY, L_ADC);
    sprintf(v, "%3d km/h", d->speed_kmh);
    oled_draw_text(UI_VALUE_X, 3 * UI_ROW_DY, v);
#endif
}

#if OLED_UI_USE_CN
#define L_RST       "\xE5\xA4\x8D\xE4\xBD\x8D"                      /* 复位   */
#define L_RST_PWR   "\xE4\xB8\x8A\xE7\x94\xB5"                      /* 上电   */
#define L_RST_SW    "\xE8\xBD\xAF\xE4\xBB\xB6"                      /* 软件   */
#define L_RST_WDT   "\xE7\x9C\x8B\xE9\x97\xA8\xE7\x8B\x97"        /* 看门狗 */
#define L_RST_OVF   "\xE6\xA0\x88\xE6\xBA\xA2"                      /* 栈溢出 */
#else
#define L_RST       "RST"
#define L_RST_PWR   "PWR"
#define L_RST_SW    "SW"
#define L_RST_WDT   "WDT"
#define L_RST_OVF   "OVF"
#endif

static void ui_draw_page_sys(const oled_ui_data_t *d)
{
    char v[24];

    oled_draw_text(UI_LABEL_X, 0 * UI_ROW_DY, L_SYS);
    oled_draw_text(UI_VALUE_X, 0 * UI_ROW_DY, d->sys_ok ? L_OK : L_FAULT);

    /* 第 2 行：网络状态（G7 上云之后才有意义，wifi_online 暂未使用） */
    oled_draw_text(UI_LABEL_X, 1 * UI_ROW_DY, L_NET);
    if (d->net_state >= 2u)
    {
        strcpy(v, L_ONLINE);
    }
    else if (d->net_err != 0u)
    {
        /* error first: the cloud task keeps the state at CONNECTING while
           it retries, so an "..." branch above would hide E1..E4 forever */
        sprintf(v, L_NOSIG " E%u", (unsigned)d->net_err);
    }
    else if (d->net_state == 1u)
    {
        strcpy(v, "...");
    }
    else
    {
        strcpy(v, "--");
    }
    oled_draw_text(UI_VALUE_X, 1 * UI_ROW_DY, v);

    oled_draw_text(UI_LABEL_X, 2 * UI_ROW_DY, L_CANIO);
    sprintf(v, "%u/%u", (unsigned)d->can_tx, (unsigned)d->can_rx);
    oled_draw_text(UI_VALUE_X, 2 * UI_ROW_DY, v);

    oled_draw_text(UI_LABEL_X, 3 * UI_ROW_DY, L_UPTIME);
    ui_format_uptime(v, d->uptime_s);
    oled_draw_text(UI_VALUE_X, 3 * UI_ROW_DY, v);
}

static void ui_draw_page_alarm(const oled_ui_data_t *d)
{
    oled_draw_text(0, 0 * UI_ROW_DY, L_ALARM);
    oled_draw_text(UI_VALUE_X, 0 * UI_ROW_DY, d->alarm_level >= 2 ? "!!!" : "!");

    oled_draw_text(0, 1 * UI_ROW_DY, d->alarm_text ? d->alarm_text : L_FAULT);

    oled_draw_text(0, 2 * UI_ROW_DY, "CAN");
    oled_draw_text(UI_VALUE_X, 2 * UI_ROW_DY, d->can_online ? L_ONLINE : L_NOSIG);

    oled_draw_text(0, 3 * UI_ROW_DY, L_MUTE);
}

/* 有告警且未静音 -> 告警页；否则显示当前页 */
static uint8_t ui_active_page(const oled_ui_data_t *d)
{
    if (d->alarm_level > 0 && !s_silenced) return UI_PAGE_ALARM;
    return (s_page < UI_PAGE_NUM) ? s_page : UI_PAGE_VEHICLE;
}

static void ui_render(void)
{
    oled_ui_data_t d;

    taskENTER_CRITICAL();
    d = s_data;
    taskEXIT_CRITICAL();

    oled_clear();
    switch (ui_active_page(&d))
    {
    case UI_PAGE_VEHICLE: ui_draw_page_vehicle(&d); break;
    case UI_PAGE_ENV:     ui_draw_page_env(&d);     break;
    case UI_PAGE_SYS:     ui_draw_page_sys(&d);     break;
    case UI_PAGE_ALARM:   ui_draw_page_alarm(&d);   break;
    default:              ui_draw_page_vehicle(&d); break;
    }
    if (d.alarm_level == 0) ui_draw_page_indicator(s_page);
    oled_refresh();
}

/* ============================== 任务 ============================== */
void oled_ui_set_data(const oled_ui_data_t *data)
{
    if (data == NULL) return;
    taskENTER_CRITICAL();
    s_data = *data;
    taskEXIT_CRITICAL();
    s_dirty = 1;
}

static void oled_ui_task(void *param)
{
    uint8_t    evt;
    uint8_t    alarm_level;
    uint32_t   last_refresh = 0;

    (void)param;

    key_scan_init();
    oled_init();                           /* 地址自适应 + 初始化，细节在 oled.h */

    for (;;)
    {
        TickType_t now;

        sysmon_heartbeat(SYSMON_TASK_OLED);
        /* vTaskDelay, not vTaskDelayUntil: one full-frame render over the
           soft I2C takes ~70 ms, far more than UI_TICK_MS.  With
           vTaskDelayUntil the wake time is always in the past, the task
           never blocks and starves the lower-priority watchdog monitor
           forever -> IWDG reset every ~2 s (root cause of the reset
           loop found on 2026-12-02).  vTaskDelay always sleeps.       */
        vTaskDelay(pdMS_TO_TICKS(UI_TICK_MS));

        taskENTER_CRITICAL();
        alarm_level = s_data.alarm_level;
        taskEXIT_CRITICAL();

        /* 1. 按键 */
        evt = key_scan_poll();
        if (evt == KEY_EVT_KEY1)                      /* 上一页 */
        {
            s_page = (s_page == 0) ? (UI_PAGE_NUM - 1) : (uint8_t)(s_page - 1);
            s_dirty = 1;
            s_force = 1;
        }
        else if (evt == KEY_EVT_KEY2)                 /* 下一页 */
        {
            s_page = (uint8_t)((s_page + 1) % UI_PAGE_NUM);
            s_dirty = 1;
            s_force = 1;
        }
        else if (evt == KEY_EVT_KEY0)                 /* 告警消音 */
        {
            if (alarm_level > 0) s_silenced = 1;
            s_dirty = 1;
            s_force = 1;
        }
        else if (evt == KEY_EVT_KEY3)                 /* 回主页 */
        {
            s_page     = UI_PAGE_VEHICLE;
            s_silenced = 0;
            s_dirty    = 1;
            s_force    = 1;
        }

        /* 2. 告警恢复后自动取消静音 */
        if (alarm_level == 0 && s_silenced) s_silenced = 0;

        /* 3. 触发刷新：按键立即刷，数据最多 100 ms 刷一次，兜底 200 ms */
        /* key events render immediately; data changes at most every
           100 ms; fallback refresh every UI_REFRESH_MS.  One render is
           ~70 ms of soft-I2C traffic and must not run every 20 ms.     */
        now = xTaskGetTickCount();
        if (s_force ||
            (s_dirty && ((now - last_refresh) >= pdMS_TO_TICKS(100))) ||
            ((now - last_refresh) >= pdMS_TO_TICKS(UI_REFRESH_MS)))
        {
            ui_render();
            last_refresh = now;
            s_dirty = 0;
            s_force = 0;
        }
    }
}

void oled_ui_start(void)
{
    memset(&s_data, 0, sizeof(s_data));
    s_data.alarm_text = L_OK;

    xTaskCreate((TaskFunction_t)oled_ui_task,
                "oled_ui",
                512,
                NULL,
                2,
                NULL);
}
