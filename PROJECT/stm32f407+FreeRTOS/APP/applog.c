#include "applog.h"
#include "FreeRTOS.h"
#include "task.h"

/* 8 条环形日志：只留最近的，写满覆盖最旧 */
#define APPLOG_RING   8u

typedef struct
{
    uint32_t    tick;    /* xTaskGetTickCount，即发生时刻 */
    uint16_t    code;
    const char *tag;     /* ASCII 模块名，指向常量字符串   */
} applog_entry_t;

static applog_entry_t s_ring[APPLOG_RING];
static uint8_t        s_wr;               /* 下一写的槽位 */
static uint16_t       s_last_code = APPLOG_OK;
static const char    *s_last_tag  = "";
static uint16_t       s_total;

void applog(uint16_t code, const char *tag)
{
    taskENTER_CRITICAL();
    s_ring[s_wr].tick = (uint32_t)xTaskGetTickCount();
    s_ring[s_wr].code = code;
    s_ring[s_wr].tag  = tag;
    s_wr = (uint8_t)((s_wr + 1u) % APPLOG_RING);
    s_last_code = code;
    s_last_tag  = tag;
    s_total++;
    taskEXIT_CRITICAL();
}

uint16_t applog_last_code(void) { return s_last_code; }
const char *applog_last_tag(void) { return s_last_tag; }
uint16_t applog_total(void) { return s_total; }

const void *applog_get(uint8_t age)
{
    uint8_t idx;

    if (age >= APPLOG_RING) return 0;
    if (s_total < APPLOG_RING && age >= s_wr) return 0;

    /* 新条目写在 s_wr-1，往回数 age 条 */
    idx = (uint8_t)((s_wr + APPLOG_RING - 1u - age) % APPLOG_RING);
    return &s_ring[idx];
}
