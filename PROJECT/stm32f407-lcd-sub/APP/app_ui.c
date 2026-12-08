#include "app_ui.h"
#include "app_rs485.h"
#include "mb_regs.h"
#include "applog.h"
#include "sysmon.h"
#include "usart1.h"
#include "lcd.h"
#include "lcd_text.h"
#include "touch.h"
#include "ui_gesture.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>
#include <string.h>

/* ======================= 文字 =======================
 * ARMCC 在中文 Windows 上按 GBK 读源文件：字符串里直接写汉字会被当成别的
 * 字符，奇数字节的还会把后面的引号一起吞掉（编译报 missing closing quote）。
 * 所以和主板 OLED 的 oled_ui.c 一样写成 \xNN 转义（汉字的 UTF-8 编码），
 * 右边的注释是原文。新加文字后运行 tools\gen_font_cn.ps1 生成字模。      */
#define T_TITLE   "\xE8\xBD\xA6\xE8\xBD\xBD\xE7\x9B\x91\xE6\xB5\x8B\xE7\xBB\x88\xE7\xAB\xAF"  /* 车载监测终端 */
#define T_OK      "\xE6\xAD\xA3\xE5\xB8\xB8"  /* 正常 */
#define T_NOTICE  "\xE6\xB3\xA8\xE6\x84\x8F"  /* 注意 */
#define T_WARN    "\xE8\xAD\xA6\xE5\x91\x8A"  /* 警告 */
#define T_WAIT    "\xE7\xAD\x89\xE5\xBE\x85\xE6\x95\xB0\xE6\x8D\xAE"  /* 等待数据 */
#define T_OFFLINE "\xE4\xB8\xBB\xE6\x9D\xBF\xE7\xA6\xBB\xE7\xBA\xBF"  /* 主板离线 */
#define T_SWIPE   "\xE6\xBB\x91\xE5\x8A\xA8\xE7\xBF\xBB\xE9\xA1\xB5"  /* 滑动翻页 */
#define T_P0      "\xE6\x95\xB4\xE8\xBD\xA6"  /* 整车 */
#define T_P1      "\xE7\x8E\xAF\xE5\xA2\x83"  /* 环境 */
#define T_P2      "\xE5\x91\x8A\xE8\xAD\xA6"  /* 告警 */
#define T_P3      "\xE7\xB3\xBB\xE7\xBB\x9F"  /* 系统 */
#define T_SPEED   "\xE8\xBD\xA6\xE9\x80\x9F"  /* 车速 */
#define T_PEDAL   "\xE5\x85\x89\xE7\x85\xA7"  /* 光照 */
#define T_ROLL    "\xE4\xBE\xA7\xE5\x80\xBE"  /* 侧倾 */
#define T_PITCH   "\xE4\xBF\xAF\xE4\xBB\xB0"  /* 俯仰 */
#define T_YAW     "\xE6\xA8\xAA\xE6\x91\x86"  /* 横摆 */
#define T_DEG     "\xE5\xBA\xA6"  /* 度 */
#define T_COOLANT "\xE5\x86\xB7\xE5\x8D\xB4\xE6\xB6\xB2"  /* 冷却液 */
#define T_AMBIENT "\xE7\x8E\xAF\xE5\xA2\x83\xE6\xB8\xA9\xE5\xBA\xA6"  /* 环境温度 */
#define T_HUMI    "\xE6\xB9\xBF\xE5\xBA\xA6"  /* 湿度 */
#define T_A_SPEED "\xE8\xB6\x85\xE9\x80\x9F"  /* 超速 */
#define T_A_WATER "\xE6\xB0\xB4\xE6\xB8\xA9"  /* 水温 */
#define T_A_IMU   "\xE5\xA7\xBF\xE6\x80\x81\xE4\xBC\xA0\xE6\x84\x9F\xE5\x99\xA8"  /* 姿态传感器 */
#define T_A_ENV   "\xE6\xB8\xA9\xE6\xB9\xBF\xE5\xBA\xA6\xE4\xBC\xA0\xE6\x84\x9F\xE5\x99\xA8"  /* 温湿度传感器 */
#define T_TRIGGER "\xE8\xA7\xA6\xE5\x8F\x91"  /* 触发 */
#define T_LINK    "\xE4\xB8\xBB\xE6\x9D\xBF"  /* 主板 */
#define T_ONLINE  "\xE5\x9C\xA8\xE7\xBA\xBF"  /* 在线 */
#define T_LOST    "\xE7\xA6\xBB\xE7\xBA\xBF"  /* 离线 */
#define T_STANDBY "\xE7\xAD\x89\xE5\xBE\x85"  /* 等待 */
#define T_RXOK    "\xE6\x8E\xA5\xE6\x94\xB6\xE5\xB8\xA7"  /* 接收帧 */
#define T_RXERR   "\xE6\xA0\xA1\xE9\xAA\x8C\xE9\x94\x99"  /* 校验错 */
#define T_ENV     "\xE6\xB8\xA9\xE6\xB9\xBF\xE5\xBA\xA6"  /* 温湿度 */
#define T_CLOUD   "\xE4\xBA\x91"  /* 云 */
#define T_TOUCH   "\xE8\xA7\xA6\xE6\x91\xB8"  /* 触摸 */
#define T_UPTIME  "\xE8\xBF\x90\xE8\xA1\x8C\xE6\x97\xB6\xE9\x97\xB4"  /* 运行时间 */


/* ============================ 可调参数 ============================ */

#define UI_TICK_MS          10u    /* 触摸扫描周期：10 ms 采样更密，短滑也不容易漏 */

/* 触摸屏的两根轴和屏幕方向的对应（滑动只看屏幕的左右方向）。
   例程默认竖屏，那时触摸 X 对应屏幕左右。本工程用横屏，屏模块跟着转了
   90°，所以触摸 Y 对应屏幕左右。如果实测"左右滑不翻页、上下滑反而翻页"，
   把 TOUCH_H_AXIS_Y 改成 0。                                            */
#define TOUCH_H_AXIS_Y      1

/* 屏幕左右方向反了（手指往右滑却翻到下一页）：改成 1 */
#define TOUCH_H_MIRROR      0

/* 滑动怎么判定（划多远算滑动、贴边和接触不良怎么处理）在 ui_gesture.h 里。
   那部分不碰硬件，电脑上就能测：tests/test_gesture.c                  */

/* 1 = 每次抬起往调试串口打一行这一下的触摸统计，见 ui_swipe_trace()。
   滑动调顺手以后改 0                                                     */
#define UI_SWIPE_DEBUG      1

/* "°" 的 UTF-8 编码，拼在格式串里用 */
#define DEG_UTF8            "\xC2\xB0"

/* ============================ 颜色（RGB565） ============================ */
#define C_BG        0x0000u    /* 背景：黑     */
#define C_FG        0xFFFFu    /* 主要文字：白 */
#define C_DIM       0x8410u    /* 次要文字：灰 */
#define C_OFF       0x2104u    /* 没点亮的指示块：深灰 */
#define C_TITLE_BG  0x39E7u    /* 顶栏：深蓝灰 */
#define C_ACCENT    0x07FFu    /* 强调：青     */
#define C_GREEN     0x07E0u
#define C_YELLOW    0xFFE0u
#define C_RED       0xF800u
#define C_ORANGE    0xFC00u

/* ============================ 版面（横屏 320x240） ============================ */
#define UI_SCREEN_W      320u
#define UI_SCREEN_H      240u
#define UI_HEADER_H      28u     /* 0 ~ 27    顶栏：标题 + 告警标记        */
#define UI_STATUS_Y      30u     /* 30 ~ 45   状态行：主板情况 + 操作提示  */
#define UI_BODY_Y        50u     /* 50 ~ 209  页面内容                    */
#define UI_BODY_H        160u
#define UI_FOOTER_Y      218u    /* 218 ~ 233 页脚：页名 + 页码点         */

static const char *const s_page_name[UI_PAGE_NUM] = { T_P0, T_P1, T_P2, T_P3 };

/* ============================ 数据快照 ============================ */

/* 主板写进来的 10 个寄存器，含义见 mb_regs.h */
typedef struct
{
    uint16_t spd;         /* ×256 km/h             */
    uint16_t pedal;       /* %，0xFFFF = 不可用     */
    uint16_t coolant;     /* ℃，有符号              */
    uint16_t ambient;
    uint16_t humi;        /* %，0xFFFF = 不可用     */
    uint16_t roll;        /* ×0.1 °，有符号         */
    uint16_t pitch;
    uint16_t yaw;         /* ×0.1 °/s，有符号       */
    uint16_t alarm;       /* 低字节等级，高字节位图 */
    uint16_t status;      /* 状态位                 */
} ui_data_t;

/* 这一拍要画的东西。和上一拍完全一样就什么都不画 */
typedef struct
{
    uint8_t   link;       /* RS485_LINK_xxx         */
    ui_data_t d;
} ui_view_t;

static ui_data_t s_data;             /* 只由 app_ui_set_data() 写 */

/* 给 LED 任务用的告警等级，以及它现在是否有意义 */
static volatile uint8_t s_alarm_level;
static volatile uint8_t s_alarm_live;

/* ============================ 数值区小工具 ============================ */

/* 一块固定位置的文字：内容和颜色都没变就不重画 */
typedef struct
{
    uint16_t x, y, w;            /* 左上角和区域宽度（会先刷成背景色） */
    uint8_t  size, scale;        /* ASCII 字号（12/16/24）和放大倍数   */
    uint16_t color;              /* 上次画的颜色                       */
    char     last[20];           /* 上次画的内容                       */
} ui_field_t;

/* 一条进度条的内芯（外框在画页面时一次性画好） */
typedef struct
{
    uint16_t x, y, w, h;
    uint8_t  last;               /* 上次画的百分比，0xFF = 还没画过 */
    uint16_t color;
} ui_bar_t;

/* 换页后页面区域已经整块刷黑，把"上次画的"清掉即可 */
static void ui_field_reset(ui_field_t *f)
{
    f->color   = 0xFFFFu;
    f->last[0] = '\0';
}

static void ui_field_set(ui_field_t *f, const char *text, uint16_t color)
{
    if ((f->color == color) && (strcmp(f->last, text) == 0)) return;

    strncpy(f->last, text, sizeof(f->last) - 1u);
    f->last[sizeof(f->last) - 1u] = '\0';
    f->color = color;
    lcd_text_box(f->x, f->y, f->w, text, f->size, f->scale, color, C_BG);
}

static void ui_bar_reset(ui_bar_t *b)
{
    b->last = 0xFFu;
}

static void ui_bar_set(ui_bar_t *b, uint8_t pct, uint16_t color)
{
    uint16_t fw;

    if (pct > 100u) pct = 100u;
    if ((pct == b->last) && (color == b->color)) return;

    LCD_Fill(b->x, b->y, (uint16_t)(b->x + b->w - 1u), (uint16_t)(b->y + b->h - 1u), C_BG);
    fw = (uint16_t)(((uint32_t)b->w * pct) / 100u);
    if (fw != 0u)
    {
        LCD_Fill(b->x, b->y, (uint16_t)(b->x + fw - 1u), (uint16_t)(b->y + b->h - 1u), color);
    }
    b->last  = pct;
    b->color = color;
}

/* 进度条的外框（画页面时一次性画好，内芯用 ui_bar_set 刷新） */
static void ui_bar_frame(uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    POINT_COLOR = C_DIM;
    LCD_DrawRectangle(x, y, (uint16_t)(x + w - 1u), (uint16_t)(y + h - 1u));
}

/* 有没有可显示的数据：只有主板在线才算 */
static uint8_t ui_has_data(const ui_view_t *v)
{
    return (v->link == RS485_LINK_ONLINE) ? 1u : 0u;
}

/* 把一个值映射成 0~100 的百分比（lo..hi 是量程） */
static uint8_t ui_pct(int32_t v, int32_t lo, int32_t hi)
{
    if (v <= lo) return 0u;
    if (v >= hi) return 100u;
    return (uint8_t)(((v - lo) * 100) / (hi - lo));
}

/* +12.5 / -3.4：带符号的一位小数 */
static void fmt_signed_1(char *buf, int16_t v10)
{
    const int32_t v = v10;

    if (v < 0) sprintf(buf, "-%ld.%ld", (long)(-v) / 10, (long)(-v) % 10);
    else       sprintf(buf, "+%ld.%ld", (long)v / 10, (long)v % 10);
}

static void fmt_uptime(char *buf, uint32_t sec)
{
    sprintf(buf, "%02u:%02u:%02u",
            (unsigned)(sec / 3600u), (unsigned)((sec % 3600u) / 60u),
            (unsigned)(sec % 60u));
}

/* ============================ 各页的数值区 ============================ */

/* 顶栏告警标记 */
static ui_field_t f_alarm = { 236, 6, 76, 16, 1, 0xFFFFu, "" };

/* 状态行左边：等待数据 / 主板离线 */
static ui_field_t f_state = { 10, UI_STATUS_Y, 150, 16, 1, 0xFFFFu, "" };

/* 页 0 整车 */
static ui_field_t f_spd   = { 12, 74, 140, 24, 2, 0xFFFFu, "" };   /* 车速大字 */
static ui_bar_t   b_spd   = { 14, 150, 132, 10, 0xFFu, 0 };
static ui_field_t f_pedal = { 240, 50, 72, 16, 1, 0xFFFFu, "" };
static ui_bar_t   b_pedal = { 174, 74, 132, 16, 0xFFu, 0 };
static ui_field_t f_roll  = { 212, 98, 84, 16, 2, 0xFFFFu, "" };
static ui_field_t f_pitch = { 212, 134, 84, 16, 2, 0xFFFFu, "" };
static ui_field_t f_yaw   = { 212, 178, 60, 16, 1, 0xFFFFu, "" };

/* 页 1 环境 */
static ui_field_t f_cool = { 96, 58, 80, 16, 2, 0xFFFFu, "" };
static ui_bar_t   b_cool = { 194, 66, 112, 16, 0xFFu, 0 };
static ui_field_t f_amb  = { 96, 108, 80, 16, 2, 0xFFFFu, "" };
static ui_bar_t   b_amb  = { 194, 116, 112, 16, 0xFFu, 0 };
static ui_field_t f_humi = { 96, 158, 80, 16, 2, 0xFFFFu, "" };
static ui_bar_t   b_humi = { 194, 166, 112, 16, 0xFFu, 0 };

/* 页 2 告警：五个告警源，顺序和 mb_regs.h 的 MB_ALARM_x 一致 */
static const uint16_t   s_alarm_bit[5] =
    { MB_ALARM_SPEED, MB_ALARM_COOLANT, MB_ALARM_ROLL, MB_ALARM_IMU, MB_ALARM_ENV };
static const char *const s_alarm_name[5] =
    { T_A_SPEED, T_A_WATER, T_ROLL, T_A_IMU, T_A_ENV };
static ui_field_t f_alarm_row[5] =
{
    { 236, 54, 72, 16, 1, 0xFFFFu, "" },
    { 236, 84, 72, 16, 1, 0xFFFFu, "" },
    { 236, 114, 72, 16, 1, 0xFFFFu, "" },
    { 236, 144, 72, 16, 1, 0xFFFFu, "" },
    { 236, 174, 72, 16, 1, 0xFFFFu, "" }
};

/* 页 3 系统 */
static ui_field_t f_link   = { 76, 56, 96, 16, 1, 0xFFFFu, "" };
static ui_field_t f_rxok   = { 76, 84, 56, 16, 1, 0xFFFFu, "" };
static ui_field_t f_rxerr  = { 216, 84, 56, 16, 1, 0xFFFFu, "" };
static ui_field_t f_touch  = { 76, 140, 150, 16, 1, 0xFFFFu, "" };
static ui_field_t f_uptime = { 76, 168, 96, 16, 1, 0xFFFFu, "" };
static uint8_t    s_sq_last = 0xFFu;       /* 四个状态方块上次怎么画的 */

/* 页 3 的四个状态方块的 x 位置，顺序：IMU / 温湿度 / CAN / 云 */
static const uint16_t s_sq_x[4] = { 44, 132, 200, 256 };

/* ============================ 画面元素 ============================ */

/* 顶栏的告警标记：正常 / 注意 / 警告，没数据时是 -- */
static void ui_draw_alarm_badge(const ui_view_t *v)
{
    const char *text  = "--";
    uint16_t    color = C_DIM;

    if (ui_has_data(v) != 0u)
    {
        switch (MB_ALARM_LEVEL(v->d.alarm))
        {
        case 0u:  text = T_OK; color = C_GREEN;  break;
        case 1u:  text = T_NOTICE; color = C_YELLOW; break;
        default:  text = T_WARN; color = C_RED;    break;
        }
    }
    ui_field_set(&f_alarm, text, color);
}

/* 状态行：只在没连上主板时提示；连上后这一行是空的 */
static void ui_draw_state_line(const ui_view_t *v)
{
    const char *text  = "";
    uint16_t    color = C_DIM;

    if (v->link == RS485_LINK_OFFLINE)
    {
        text  = T_OFFLINE;
        color = C_RED;
    }
    else if (v->link == RS485_LINK_WAIT)
    {
        text = T_WAIT;
    }
    ui_field_set(&f_state, text, color);
}

static void ui_draw_footer(uint8_t page)
{
    uint8_t i;

    lcd_text_box(10, UI_FOOTER_Y, 80, s_page_name[page], 16, 1, C_FG, C_BG);

    for (i = 0; i < UI_PAGE_NUM; i++)
    {
        const uint16_t x = (uint16_t)(128u + 20u * i);

        LCD_Fill(x, 222, (uint16_t)(x + 9u), 231, (i == page) ? C_ACCENT : C_OFF);
    }
}

/* ---- 页 0 整车 ---- */

static void page_vehicle_static(void)
{
    lcd_text_draw(12, 54, T_SPEED, 16, 1, C_DIM);
    lcd_text_draw(12, 126, "km/h", 16, 1, C_DIM);
    ui_bar_frame(12, 148, 136, 14);

    LCD_Fill(160, UI_BODY_Y, 160, (uint16_t)(UI_BODY_Y + UI_BODY_H - 1u), C_DIM);

    lcd_text_draw(172, 50, T_PEDAL, 16, 1, C_DIM);
    ui_bar_frame(172, 72, 136, 22);
    lcd_text_draw(172, 104, T_ROLL, 16, 1, C_DIM);
    lcd_text_draw(300, 106, T_DEG, 16, 1, C_DIM);
    lcd_text_draw(172, 142, T_PITCH, 16, 1, C_DIM);
    lcd_text_draw(300, 144, T_DEG, 16, 1, C_DIM);
    lcd_text_draw(172, 180, T_YAW, 16, 1, C_DIM);
    lcd_text_draw(276, 178, DEG_UTF8 "/s", 16, 1, C_DIM);
}

static void page_vehicle_update(const ui_view_t *v)
{
    char buf[20];

    if ((ui_has_data(v) != 0u) && ((v->d.status & MB_STATUS_VALID) != 0u))
    {
        /* ×256 的寄存器换成一位小数，四舍五入 */
        const uint32_t t = (((uint32_t)v->d.spd * 10u) + 128u) >> 8;

        sprintf(buf, "%lu.%lu", (unsigned long)(t / 10u), (unsigned long)(t % 10u));
        ui_field_set(&f_spd, buf, C_FG);
        ui_bar_set(&b_spd, ui_pct((int32_t)v->d.spd, 0, 120L * 256L), C_ACCENT);

        if (v->d.pedal <= 100u)
        {
            sprintf(buf, "%u %%", v->d.pedal);
            ui_field_set(&f_pedal, buf, C_FG);
            ui_bar_set(&b_pedal, (uint8_t)v->d.pedal,
                       (v->d.pedal > 90u) ? C_ORANGE : C_ACCENT);
        }
        else
        {
            ui_field_set(&f_pedal, "--", C_DIM);
            ui_bar_set(&b_pedal, 0u, C_ACCENT);
        }
    }
    else
    {
        ui_field_set(&f_spd, "--", C_DIM);
        ui_bar_set(&b_spd, 0u, C_ACCENT);
        ui_field_set(&f_pedal, "--", C_DIM);
        ui_bar_set(&b_pedal, 0u, C_ACCENT);
    }

    if ((ui_has_data(v) != 0u) && ((v->d.status & MB_STATUS_IMU) != 0u))
    {
        fmt_signed_1(buf, (int16_t)v->d.roll);
        ui_field_set(&f_roll, buf, C_FG);
        fmt_signed_1(buf, (int16_t)v->d.pitch);
        ui_field_set(&f_pitch, buf, C_FG);
        fmt_signed_1(buf, (int16_t)v->d.yaw);
        ui_field_set(&f_yaw, buf, C_FG);
    }
    else
    {
        ui_field_set(&f_roll, "--", C_DIM);
        ui_field_set(&f_pitch, "--", C_DIM);
        ui_field_set(&f_yaw, "--", C_DIM);
    }
}

/* ---- 页 1 环境 ---- */

static void page_env_static(void)
{
    lcd_text_draw(12, 66, T_COOLANT, 16, 1, C_DIM);
    ui_bar_frame(192, 64, 116, 20);
    lcd_text_draw(12, 116, T_AMBIENT, 16, 1, C_DIM);
    ui_bar_frame(192, 114, 116, 20);
    lcd_text_draw(12, 166, T_HUMI, 16, 1, C_DIM);
    ui_bar_frame(192, 164, 116, 20);
}

static void page_env_update(const ui_view_t *v)
{
    char buf[20];

    /* 冷却液温来自 CAN，温湿度来自 DHT11，各看各的状态位 */
    if ((ui_has_data(v) != 0u) && ((v->d.status & MB_STATUS_CAN) != 0u))
    {
        const int16_t cool = (int16_t)v->d.coolant;

        sprintf(buf, "%d" DEG_UTF8 "C", cool);
        ui_field_set(&f_cool, buf, C_FG);
        ui_bar_set(&b_cool, ui_pct(cool, 40, 120), (cool >= 95) ? C_RED : C_ACCENT);
    }
    else
    {
        ui_field_set(&f_cool, "--", C_DIM);
        ui_bar_set(&b_cool, 0u, C_ACCENT);
    }

    if ((ui_has_data(v) != 0u) && ((v->d.status & MB_STATUS_DHT11) != 0u))
    {
        const int16_t amb = (int16_t)v->d.ambient;

        sprintf(buf, "%d" DEG_UTF8 "C", amb);
        ui_field_set(&f_amb, buf, C_FG);
        ui_bar_set(&b_amb, ui_pct(amb, -40, 60), C_ACCENT);

        if (v->d.humi <= 100u)
        {
            sprintf(buf, "%u %%", v->d.humi);
            ui_field_set(&f_humi, buf, C_FG);
            ui_bar_set(&b_humi, (uint8_t)v->d.humi, C_ACCENT);
        }
        else
        {
            ui_field_set(&f_humi, "--", C_DIM);
            ui_bar_set(&b_humi, 0u, C_ACCENT);
        }
    }
    else
    {
        ui_field_set(&f_amb, "--", C_DIM);
        ui_bar_set(&b_amb, 0u, C_ACCENT);
        ui_field_set(&f_humi, "--", C_DIM);
        ui_bar_set(&b_humi, 0u, C_ACCENT);
    }
}

/* ---- 页 2 告警 ---- */

static void page_alarm_static(void)
{
    uint8_t i;

    for (i = 0; i < 5u; i++)
    {
        lcd_text_draw(12, (uint16_t)(54u + 30u * i), s_alarm_name[i], 16, 1, C_FG);
    }
}

static void page_alarm_update(const ui_view_t *v)
{
    const uint8_t bits = MB_ALARM_BITS(v->d.alarm);
    uint8_t i;

    for (i = 0; i < 5u; i++)
    {
        if (ui_has_data(v) == 0u)
        {
            ui_field_set(&f_alarm_row[i], "--", C_DIM);
        }
        else if ((bits & s_alarm_bit[i]) != 0u)
        {
            ui_field_set(&f_alarm_row[i], T_TRIGGER, C_RED);
        }
        else
        {
            ui_field_set(&f_alarm_row[i], T_OK, C_GREEN);
        }
    }
}

/* ---- 页 3 系统 ---- */

static void page_sys_static(void)
{
    lcd_text_draw(12, 56, T_LINK, 16, 1, C_DIM);
    lcd_text_draw(12, 84, T_RXOK, 16, 1, C_DIM);
    lcd_text_draw(152, 84, T_RXERR, 16, 1, C_DIM);
    lcd_text_draw(12, 112, "IMU", 16, 1, C_DIM);
    lcd_text_draw(80, 112, T_ENV, 16, 1, C_DIM);
    lcd_text_draw(168, 112, "CAN", 16, 1, C_DIM);
    lcd_text_draw(236, 112, T_CLOUD, 16, 1, C_DIM);
    lcd_text_draw(12, 140, T_TOUCH, 16, 1, C_DIM);
    lcd_text_draw(12, 168, T_UPTIME, 16, 1, C_DIM);
}

static void page_sys_update(const ui_view_t *v, const char *touch_text, uint32_t uptime_s)
{
    const char *text;
    uint16_t    color;
    uint16_t    rx_ok  = 0;
    uint16_t    rx_err = 0;
    uint8_t     lit    = 0u;
    uint8_t     i;
    char        buf[24];

    switch (v->link)
    {
    case RS485_LINK_ONLINE:  text = T_ONLINE; color = C_GREEN; break;
    case RS485_LINK_OFFLINE: text = T_LOST; color = C_RED;   break;
    default:                 text = T_STANDBY; color = C_DIM;   break;
    }
    ui_field_set(&f_link, text, color);

    app_rs485_stats(&rx_ok, &rx_err);
    sprintf(buf, "%u", rx_ok);
    ui_field_set(&f_rxok, buf, C_FG);
    sprintf(buf, "%u", rx_err);
    ui_field_set(&f_rxerr, buf, (rx_err != 0u) ? C_RED : C_FG);

    /* 四个状态方块：亮 = 在线，灭 = 离线。没数据时全灭 */
    if (ui_has_data(v) != 0u)
    {
        if ((v->d.status & MB_STATUS_IMU)   != 0u) lit |= 0x01u;
        if ((v->d.status & MB_STATUS_DHT11) != 0u) lit |= 0x02u;
        if ((v->d.status & MB_STATUS_CAN)   != 0u) lit |= 0x04u;
        if ((v->d.status & MB_STATUS_MQTT)  != 0u) lit |= 0x08u;
    }
    if (lit != s_sq_last)
    {
        for (i = 0; i < 4u; i++)
        {
            LCD_Fill(s_sq_x[i], 115, (uint16_t)(s_sq_x[i] + 9u), 124,
                     ((lit & (uint8_t)(1u << i)) != 0u) ? C_GREEN : C_OFF);
        }
        s_sq_last = lit;
    }

    ui_field_set(&f_touch, touch_text, C_FG);

    fmt_uptime(buf, uptime_s);
    ui_field_set(&f_uptime, buf, C_FG);
}

/* ============================ 触摸滑动 ============================ */

/* 判定本身在 ui_gesture.c。这里只做三件事：
   读触摸屏 → 把原始坐标换成屏幕的左右 / 上下 → 喂给 ui_gesture，按结果换页 */

static ui_gesture_t s_gesture;
static uint8_t  s_touched;       /* 这一拍手指是否按着（给系统页显示） */
static uint16_t s_tx, s_ty;      /* 最近一次稳定的原始坐标 */

#if UI_SWIPE_DEBUG
/* 一下按压的统计，抬起时打到调试串口，长这样：
       touch: next ok=5 bad=1 h=4095..3000 v=2050..2100
   ok / bad   这一下里读数稳、不稳各几拍
   h、v       这一下扫过的范围，已经换成屏幕方向（h 左右、v 上下）
   最前面    判成了什么：next 下一页 / prev 上一页 / none 没翻
   哪一下没翻页，拿这一行就能看出触摸屏当时给了什么数                  */
static uint16_t s_sw_ok;
static uint16_t s_sw_bad;
static uint16_t s_sw_hmin, s_sw_hmax;
static uint16_t s_sw_vmin, s_sw_vmax;
static char     s_sw_verdict[8];

static void ui_swipe_trace(uint8_t down, uint8_t valid, uint16_t h, uint16_t v,
                           uint8_t gesture)
{
    char buf[80];

    if (down == 0u)
    {
        if (gesture != UI_GESTURE_END) return;

        sprintf(buf, "touch: %s ok=%u bad=%u h=%u..%u v=%u..%u\r\n",
                s_sw_verdict, s_sw_ok, s_sw_bad,
                s_sw_hmin, s_sw_hmax, s_sw_vmin, s_sw_vmax);
        usart1_puts(buf);

        s_sw_ok  = 0u;                 /* 清掉，给下一下用 */
        s_sw_bad = 0u;
        return;
    }

    if (valid == 0u)
    {
        s_sw_bad++;
        return;
    }

    if (s_sw_ok == 0u)                 /* 这一下的第一个有效点 */
    {
        s_sw_hmin = h;
        s_sw_hmax = h;
        s_sw_vmin = v;
        s_sw_vmax = v;
        strcpy(s_sw_verdict, "none");
    }
    else
    {
        if (h < s_sw_hmin) s_sw_hmin = h;
        if (h > s_sw_hmax) s_sw_hmax = h;
        if (v < s_sw_vmin) s_sw_vmin = v;
        if (v > s_sw_vmax) s_sw_vmax = v;
    }
    s_sw_ok++;

    if (gesture == UI_GESTURE_NEXT)       strcpy(s_sw_verdict, "next");
    else if (gesture == UI_GESTURE_PREV)  strcpy(s_sw_verdict, "prev");
}
#endif

/* 扫一次触摸。划够了 ui_gesture 当场给出"上一页 / 下一页"，在这里改 *page */
static void ui_poll_touch(uint8_t *page)
{
    uint16_t x = 0u;
    uint16_t y = 0u;
    uint16_t h;
    uint16_t v;
    uint8_t  valid;
    uint8_t  down;
    uint8_t  gesture;

    valid = touch_read(&x, &y);
    down  = (uint8_t)((valid != 0u) || (touch_pressed() != 0u));

    s_touched = down;
    if (valid != 0u)
    {
        s_tx = x;
        s_ty = y;
    }

    /* 原始坐标 → 屏幕方向：h 沿左右、往右增大；v 沿上下 */
#if TOUCH_H_AXIS_Y
    h = y;
    v = x;
#else
    h = x;
    v = y;
#endif
#if TOUCH_H_MIRROR
    h = (uint16_t)(4095u - h);
#endif

    gesture = ui_gesture_feed(&s_gesture, down, valid, h, v);
#if UI_SWIPE_DEBUG
    ui_swipe_trace(down, valid, h, v, gesture);
#endif

    /* 和手机一样：往左划看下一页，往右划看上一页，循环 */
    if (gesture == UI_GESTURE_NEXT)
    {
        *page = (uint8_t)((*page + 1u) % UI_PAGE_NUM);
    }
    else if (gesture == UI_GESTURE_PREV)
    {
        *page = (uint8_t)((*page == 0u) ? (UI_PAGE_NUM - 1u) : (*page - 1u));
    }
}

/* ============================ 编排 ============================ */

static uint8_t s_page;

/* 整页重画：刷黑页面区域、画固定的标签和边框、清掉各数值区的记忆 */
static void ui_enter_page(uint8_t page)
{
    uint8_t i;

    LCD_Fill(0, UI_BODY_Y, (uint16_t)(UI_SCREEN_W - 1u),
             (uint16_t)(UI_BODY_Y + UI_BODY_H - 1u), C_BG);

    switch (page)
    {
    case 0u:
        ui_field_reset(&f_spd);   ui_bar_reset(&b_spd);
        ui_field_reset(&f_pedal); ui_bar_reset(&b_pedal);
        ui_field_reset(&f_roll);
        ui_field_reset(&f_pitch);
        ui_field_reset(&f_yaw);
        page_vehicle_static();
        break;

    case 1u:
        ui_field_reset(&f_cool); ui_bar_reset(&b_cool);
        ui_field_reset(&f_amb);  ui_bar_reset(&b_amb);
        ui_field_reset(&f_humi); ui_bar_reset(&b_humi);
        page_env_static();
        break;

    case 2u:
        for (i = 0; i < 5u; i++) ui_field_reset(&f_alarm_row[i]);
        page_alarm_static();
        break;

    default:
        ui_field_reset(&f_link);
        ui_field_reset(&f_rxok);
        ui_field_reset(&f_rxerr);
        ui_field_reset(&f_touch);
        ui_field_reset(&f_uptime);
        s_sq_last = 0xFFu;
        page_sys_static();
        break;
    }
    ui_draw_footer(page);
}

/* 把这一拍该画的东西都画一遍；没变的数值区会自己跳过 */
static void ui_render(const ui_view_t *v, const char *touch_text, uint32_t uptime_s)
{
    ui_draw_alarm_badge(v);
    ui_draw_state_line(v);

    switch (s_page)
    {
    case 0u:  page_vehicle_update(v); break;
    case 1u:  page_env_update(v);     break;
    case 2u:  page_alarm_update(v);   break;
    default:  page_sys_update(v, touch_text, uptime_s); break;
    }
}

void app_ui_set_data(const uint16_t *regs)
{
    if (regs == 0) return;

    taskENTER_CRITICAL();
    memcpy(&s_data, regs, sizeof(s_data));
    taskEXIT_CRITICAL();
}

uint8_t app_ui_alarm_level(void)
{
    if (s_alarm_live != 0u) return s_alarm_level;
    return 0u;
}

static void ui_task(void *param)
{
    ui_view_t  view;
    ui_view_t  last;
    char       touch_text[24];
    uint32_t   uptime_s;
    uint8_t    page  = 0;
    uint8_t    force = 1;            /* 刚换过页：这一拍必须画 */
    uint8_t    changed;
    char       buf[64];

    (void)param;

    memset(&view, 0, sizeof(view));
    memset(&last, 0, sizeof(last));

    touch_init();
    ui_gesture_reset(&s_gesture);
    LCD_Init();                         /* 约 400 ms：复位 + 写初始化序列 */
    LCD_Display_Dir(1);                 /* 横屏 320x240 */

    sprintf(buf, "lcd_sub: LCD ID=0x%04X\r\n", (unsigned)lcddev.id);
    usart1_puts(buf);
    if (lcddev.id != 0x9341u)
    {
        applog(APPLOG_E_LCD_ID, "lcd");     /* 屏不亮时先看调试串口这一行 */
    }

    LCD_Clear(C_BG);
    LCD_Fill(0, 0, (uint16_t)(UI_SCREEN_W - 1u), (uint16_t)(UI_HEADER_H - 1u), C_TITLE_BG);
    lcd_text_draw(10, 6, T_TITLE, 16, 1, C_FG);
    lcd_text_draw(246, UI_STATUS_Y, T_SWIPE, 16, 1, C_DIM);
    ui_enter_page(page);

    for (;;)
    {
        sysmon_heartbeat(SYSMON_TASK_UI);
        /* vTaskDelay 而不是 vTaskDelayUntil：一拍里画多少东西不固定，
           绝不能出现"醒来已经过期、于是不睡"的情况（见 oled_ui.c 的教训） */
        vTaskDelay(pdMS_TO_TICKS(UI_TICK_MS));

        /* 1. 触摸：滑动就换页 */
        ui_poll_touch(&page);
        if (page != s_page)
        {
            s_page = page;
            ui_enter_page(page);
            force = 1;
        }

        /* 2. 取数据：只有主板在线时才显示真实值，离线由 ui_has_data() 挡成 "--" */
        view.link = app_rs485_link();
        taskENTER_CRITICAL();
        view.d = s_data;
        taskEXIT_CRITICAL();
        s_alarm_level = MB_ALARM_LEVEL(view.d.alarm);
        s_alarm_live  = (uint8_t)((view.link == RS485_LINK_ONLINE) ? 1u : 0u);

        /* 3. 数据变了、或者刚换过页，才重画。
              系统页上的触摸坐标和运行时间不依赖数据，每一拍都要刷。 */
        changed = (uint8_t)((memcmp(&view, &last, sizeof(view)) != 0) || (force != 0u));
        if ((changed != 0u) || (s_page == 3u))
        {
            if (s_touched != 0u) sprintf(touch_text, "x=%u y=%u", s_tx, s_ty);
            else                 strcpy(touch_text, "--");

            uptime_s = xTaskGetTickCount() / pdMS_TO_TICKS(1000u);
            ui_render(&view, touch_text, uptime_s);
            last  = view;
            force = 0u;
        }
    }
}

void app_ui_start(void)
{
    BaseType_t ret;

    memset(&s_data, 0, sizeof(s_data));

    ret = xTaskCreate((TaskFunction_t)ui_task,
                      (const char    *)"ui",
                      (uint16_t       )768,
                      (void          *)NULL,
                      (UBaseType_t    )2,
                      (TaskHandle_t  *)NULL);
    configASSERT(ret == pdPASS);
}
