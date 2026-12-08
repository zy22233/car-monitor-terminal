#include "ui_gesture.h"

/* 起点的可信程度 */
#define TRUST_NONE     0u     /* 还没有可用的一步（ah、av 为 0）               */
#define TRUST_PENDING  1u     /* 迈了一大步，要下一拍同方向再划才算             */
#define TRUST_OK       2u     /* 起点可信，累加的位移可以拿来判定              */

static int32_t iabs(int32_t a)
{
    return (a < 0) ? -a : a;
}

/* 这一步算不算"手指落下去之后只挪了一点" */
static uint8_t is_small_step(int32_t dh, int32_t dv)
{
    return ((iabs(dh) <= UI_SWIPE_START_STEP) && (iabs(dv) <= UI_SWIPE_START_STEP)) ? 1u : 0u;
}

void ui_gesture_reset(ui_gesture_t *g)
{
    g->active = 0u;
    g->idle   = 0u;
    g->fired  = 0u;
    g->seen   = 0u;
    g->trust  = TRUST_NONE;
    g->gap    = 0u;
    g->h      = 0u;
    g->v      = 0u;
    g->ah     = 0;
    g->av     = 0;
}

uint8_t ui_gesture_feed(ui_gesture_t *g, uint8_t down, uint8_t valid, uint16_t h, uint16_t v)
{
    int32_t limit;
    int32_t dh;
    int32_t dv;

    if (down == 0u)
    {
        if (g->active == 0u) return UI_GESTURE_NONE;

        g->idle++;
        if (g->gap < 255u) g->gap++;
        if (g->idle < UI_SWIPE_RELEASE) return UI_GESTURE_NONE;  /* 断得太短：不算抬起 */

        ui_gesture_reset(g);                                     /* 真的抬起了 */
        return UI_GESTURE_END;
    }

    if (g->active == 0u)                 /* 刚按下：新的一下，从头算 */
    {
        ui_gesture_reset(g);
        g->active = 1u;
    }
    g->idle = 0u;

    if (valid == 0u)                     /* 按着，但这一拍读数不稳 */
    {
        if (g->gap < 255u) g->gap++;
        return UI_GESTURE_NONE;
    }

    if (g->seen == 0u)                   /* 第一个有效点：先记下，等下一拍确认 */
    {
        g->seen = 1u;
        g->h   = h;
        g->v   = v;
        g->gap = 0u;
        return UI_GESTURE_NONE;
    }

    /* 两个有效点之间隔了几拍，手指能走的距离就放宽几倍 */
    limit = (int32_t)UI_SWIPE_MAX_STEP * (int32_t)(g->gap + 1u);
    dh    = (int32_t)h - (int32_t)g->h;
    dv    = (int32_t)v - (int32_t)g->v;
    g->h   = h;
    g->v   = v;
    g->gap = 0u;

    if ((iabs(dh) > limit) || (iabs(dv) > limit))
    {
        /* 不像手指走的：这一步不计。等确认的那一大步也就此作废 */
        if (g->trust == TRUST_PENDING)
        {
            g->trust = TRUST_NONE;
            g->ah    = 0;
            g->av    = 0;
        }
        return UI_GESTURE_NONE;
    }

    /* 上一大步还等着确认：这一拍朝同方向接着划，它才算数 */
    if (g->trust == TRUST_PENDING)
    {
        if ((dh * g->ah > 0) && (iabs(dh) * 4 >= iabs(g->ah)))
        {
            g->trust = TRUST_OK;
        }
        else
        {
            g->trust = TRUST_NONE;       /* 它是起点的乱读：作废，从上一个点重新起步 */
            g->ah    = 0;
            g->av    = 0;
        }
    }

    if (g->trust == TRUST_OK)
    {
        g->ah += dh;
        g->av += dv;
    }
    else
    {
        g->ah    = dh;                   /* 起点的第一步 */
        g->av    = dv;
        g->trust = (is_small_step(dh, dv) != 0u) ? TRUST_OK : TRUST_PENDING;
        if (g->trust == TRUST_PENDING) return UI_GESTURE_NONE;
    }

    if (g->fired != 0u) return UI_GESTURE_NONE;

    if ((iabs(g->ah) >= UI_SWIPE_MIN) &&
        ((iabs(g->ah) * UI_SWIPE_RATIO_DEN) >= (UI_SWIPE_RATIO_NUM * iabs(g->av))))
    {
        g->fired = 1u;
        return (g->ah > 0) ? UI_GESTURE_PREV : UI_GESTURE_NEXT;
    }
    return UI_GESTURE_NONE;
}
