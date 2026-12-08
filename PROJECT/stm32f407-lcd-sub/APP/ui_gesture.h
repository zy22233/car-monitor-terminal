#ifndef __UI_GESTURE_H
#define __UI_GESTURE_H

#include <stdint.h>

/* 触摸滑动的判定（纯逻辑，不碰硬件，电脑上能测）
 *
 * app_ui.c 每一拍把触摸屏的情况喂进来一次：
 *   down    手指是否按着
 *   valid   这一拍有没有可信的坐标
 *   h、v    原始坐标换算到屏幕方向：h 沿左右（往右增大），v 沿上下
 * 往左或往右划够 UI_SWIPE_MIN 时当场返回"下一页 / 上一页"，不用等抬起。
 * 和手机一样：往左划看下一页，往右划看上一页。
 *
 * 屏幕哪里都能滑，贴着左右边缘也行。电阻屏落指那几拍读数常常不稳，
 * 贴边时还会跳到 0 或 4095，所以做了三件事：
 *   起点要确认      第一个点先不作数，要下一拍离它够近才认；一下迈出一大步的
 *                   （多半是起点的乱读）要再有一拍朝同方向划才算
 *   断一下不算抬起  按住途中接触不良，断开不到 UI_SWIPE_RELEASE 拍照样是同一下
 *   跳变只丢一步    位移一拍一拍累加，两拍之间差得不像手指走的就跳过这一步，
 *                   前面划过的仍然算数
 * 一下按压只翻一页：翻过之后要等手指真的抬起才重新开始。                        */

#define UI_GESTURE_NONE   0u     /* 没有滑动                        */
#define UI_GESTURE_PREV   1u     /* 往右划够了：看上一页             */
#define UI_GESTURE_NEXT   2u     /* 往左划够了：看下一页             */
#define UI_GESTURE_END    3u     /* 手指抬起来了，这一下结束         */

/* ---------------------------- 可调参数 ----------------------------
 * 数值都是触摸屏的原始值（0~4095），一拍 = app_ui.c 的 UI_TICK_MS     */

/* 左右至少划过这么多才算滑动，并且左右位移至少是上下的
   UI_SWIPE_RATIO_NUM / UI_SWIPE_RATIO_DEN 倍（3/2 = 1.5 倍）：
   防止斜着点一下也翻页。250 大约是屏宽的 1/16（原始值满量程 4095）     */
#define UI_SWIPE_MIN        250
#define UI_SWIPE_RATIO_NUM  3
#define UI_SWIPE_RATIO_DEN  2

/* 起点确认：和第一个点相差不超过它的，当作落指时手指还没动，直接认这个起点；
   超过的（一大步）要先看下一拍是不是朝同方向接着划                       */
#define UI_SWIPE_START_STEP 200

/* 已经起步以后，相邻两个有效点之间手指最多走这么多（中间隔了几拍就放宽几倍），
   超过的当作读数跳变，这一步不计                                         */
#define UI_SWIPE_MAX_STEP   1200

/* 连续这么多拍没按下才算抬起                                             */
#define UI_SWIPE_RELEASE    2

typedef struct
{
    uint8_t  active;    /* 1 = 这一下按压还没结束          */
    uint8_t  idle;      /* 已经连续几拍没按下              */
    uint8_t  fired;     /* 这一下已经翻过页                */
    uint8_t  seen;      /* 1 = 已经记下第一个有效点        */
    uint8_t  trust;     /* 起点可不可信，见 ui_gesture.c   */
    uint8_t  gap;       /* 上一个有效点之后过了几拍        */
    uint16_t h, v;      /* 上一个有效点                    */
    int32_t  ah, av;    /* 从起点算起的累计位移            */
} ui_gesture_t;

void    ui_gesture_reset(ui_gesture_t *g);

/* 喂一拍。返回 UI_GESTURE_xxx；只有 UI_GESTURE_PREV / NEXT 需要界面去翻页。
   valid 为 0 时 h、v 不用给。                                             */
uint8_t ui_gesture_feed(ui_gesture_t *g, uint8_t down, uint8_t valid, uint16_t h, uint16_t v);

#endif
