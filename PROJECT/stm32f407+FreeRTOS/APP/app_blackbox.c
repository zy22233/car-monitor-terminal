#include "app_blackbox.h"
#include "w25q128.h"
#include "usart1.h"
#include "app_alarm.h"
#include "sysmon.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>
#include <string.h>

/* ---------------- 存储布局 ----------------
 * 16 MB = 4096 个 4 KB 扇区。
 * 每个扇区：
 *   偏移 0    32 字节扇区头（写满时落盘）
 *   偏移 32   127 条 32 字节记录
 * 扇区头里的 first_seq / last_seq / count 用来在启动时快速定位。
 */
#define BB_SECTORS          4096u
#define BB_SECTOR_SIZE      4096u
#define BB_DATA_OFFSET      32u
#define BB_REC_SIZE         32u
#define BB_REC_PER_SECTOR   127u
#define BB_QUEUE_LEN        8u

#define BB_REC_MAGIC        0x42425231u   /* "BBR1" */
#define BB_HDR_MAGIC        0x42424831u   /* "BBH1" */

typedef struct
{
    uint32_t magic;
    uint32_t seq;
    uint32_t uptime_s;
    uint16_t boot_count;
    uint8_t  type;
    uint8_t  level;
    uint16_t bits;
    int16_t  speed_kmh;
    int16_t  coolant_c;
    int16_t  roll_d10;
    int16_t  pitch_d10;
    uint8_t  source;
    uint8_t  reserved[3];
    uint16_t crc;
} bb_record_t;

typedef struct
{
    uint32_t magic;
    uint32_t first_seq;
    uint32_t last_seq;
    uint16_t count;
    uint16_t sector;
    uint8_t  reserved[14];
    uint16_t crc;
} bb_header_t;

/* 编译期检查：结构体必须正好 32 字节，否则 Flash 里的布局会错位 */
typedef char bb_record_size_check[(sizeof(bb_record_t) == BB_REC_SIZE) ? 1 : -1];
typedef char bb_header_size_check[(sizeof(bb_header_t) == 32u) ? 1 : -1];

static bb_record_t s_queue[BB_QUEUE_LEN];
static volatile uint8_t s_q_head;
static volatile uint8_t s_q_tail;
static volatile uint16_t s_dump_req;

static uint32_t s_seq;              /* 下一条记录的序号，仅写任务访问 */
static uint16_t s_write_sector;
static uint16_t s_write_offset;     /* 扇区内字节偏移，32..4096 */
static uint16_t s_newest_sector;
static uint16_t s_newest_count;
static uint32_t s_sector_first_seq;
static uint16_t s_boot_count;
static uint32_t s_dropped;
static uint8_t  s_ready;

static uint16_t bb_crc16(const uint8_t *p, uint16_t n)
{
    uint16_t crc = 0xFFFFu;
    uint8_t  i;

    while (n-- > 0u)
    {
        crc ^= (uint16_t)((uint16_t)(*p++) << 8);
        for (i = 0; i < 8u; i++)
        {
            if ((crc & 0x8000u) != 0u)
            {
                crc = (uint16_t)((crc << 1) ^ 0x1021u);
            }
            else
            {
                crc = (uint16_t)(crc << 1);
            }
        }
    }
    return crc;
}

static const char *bb_type_name(uint8_t type)
{
    if (type == BB_EVT_BOOT)      return "BOOT";
    if (type == BB_EVT_ALARM)     return "ALARM";
    if (type == BB_EVT_THRESHOLD) return "THRESH";
    return "?";
}

static void bb_queue_put(const bb_record_t *r)
{
    uint8_t next;

    next = (uint8_t)((s_q_head + 1u) % BB_QUEUE_LEN);
    taskENTER_CRITICAL();
    if (next != s_q_tail)
    {
        s_queue[s_q_head] = *r;
        s_q_head = next;
    }
    else
    {
        s_dropped++;
    }
    taskEXIT_CRITICAL();
}

static uint8_t bb_queue_get(bb_record_t *r)
{
    uint8_t ok = 0u;

    taskENTER_CRITICAL();
    if (s_q_tail != s_q_head)
    {
        *r = s_queue[s_q_tail];
        s_q_tail = (uint8_t)((s_q_tail + 1u) % BB_QUEUE_LEN);
        ok = 1u;
    }
    taskEXIT_CRITICAL();
    return ok;
}

static void bb_make_record(bb_record_t *r, uint8_t type, uint8_t level,
                           uint16_t bits, int16_t speed, int16_t coolant,
                           int16_t roll, int16_t pitch, uint8_t source)
{
    memset(r, 0, sizeof(*r));
    r->magic      = BB_REC_MAGIC;
    r->uptime_s   = (uint32_t)(xTaskGetTickCount() / configTICK_RATE_HZ);
    r->boot_count = s_boot_count;
    r->type       = type;
    r->level      = level;
    r->bits       = bits;
    r->speed_kmh  = speed;
    r->coolant_c  = coolant;
    r->roll_d10   = roll;
    r->pitch_d10  = pitch;
    r->source     = source;
}

static uint8_t bb_header_valid(const bb_header_t *h, uint16_t sector)
{
    if (h->magic != BB_HDR_MAGIC) return 0u;
    if (h->sector != sector) return 0u;
    if (h->count != BB_REC_PER_SECTOR) return 0u;
    if (h->crc != bb_crc16((const uint8_t *)h, 30u)) return 0u;
    return 1u;
}

static void bb_write_sector_header(uint16_t sector, uint32_t first_seq,
                                   uint32_t last_seq, uint16_t count)
{
    bb_header_t h;

    memset(&h, 0, sizeof(h));
    h.magic     = BB_HDR_MAGIC;
    h.first_seq = first_seq;
    h.last_seq  = last_seq;
    h.count     = count;
    h.sector    = sector;
    h.crc       = bb_crc16((const uint8_t *)&h, 30u);

    w25q128_page_program((uint32_t)sector * BB_SECTOR_SIZE,
                         (const uint8_t *)&h, 32u);
}

/* 从指定扇区恢复“写满了但扇区头还没落盘”的记录 */
static void bb_recover_partial(uint16_t sector, uint32_t min_seq)
{
    uint32_t base;
    uint16_t i;
    uint16_t count = 0u;
    uint32_t first_seq = 0u;
    uint32_t last_seq = 0u;
    bb_record_t r;

    base = (uint32_t)sector * BB_SECTOR_SIZE + BB_DATA_OFFSET;

    for (i = 0; i < BB_REC_PER_SECTOR; i++)
    {
        w25q128_read(base + (uint32_t)i * BB_REC_SIZE, (uint8_t *)&r, BB_REC_SIZE);
        if (r.magic != BB_REC_MAGIC) break;
        if (r.crc != bb_crc16((const uint8_t *)&r, 30u)) break;
        if ((int32_t)(r.seq - min_seq) <= 0) break;

        if (count == 0u) first_seq = r.seq;
        count++;
        last_seq = r.seq;
    }

    if (count == 0u) return;

    s_newest_sector   = sector;
    s_newest_count    = count;
    s_seq             = last_seq + 1u;
    s_write_sector    = sector;
    s_write_offset    = (uint16_t)(BB_DATA_OFFSET + (uint32_t)count * BB_REC_SIZE);
    s_sector_first_seq = first_seq;

    if (s_write_offset >= BB_SECTOR_SIZE)
    {
        bb_write_sector_header(sector, first_seq, last_seq, BB_REC_PER_SECTOR);
        s_write_sector = (uint16_t)((sector + 1u) % BB_SECTORS);
        s_write_offset = BB_DATA_OFFSET;
    }
}

static void bb_scan(void)
{
    uint16_t sector;
    uint8_t  found = 0u;
    uint32_t newest_seq = 0u;
    bb_header_t h;

    s_seq             = 1u;
    s_write_sector    = 0u;
    s_write_offset    = BB_DATA_OFFSET;
    s_newest_sector   = 0u;
    s_newest_count    = 0u;
    s_sector_first_seq = 1u;

    for (sector = 0; sector < BB_SECTORS; sector++)
    {
        w25q128_read((uint32_t)sector * BB_SECTOR_SIZE, (uint8_t *)&h, 32u);
        if (bb_header_valid(&h, sector) == 0u) continue;

        if ((found == 0u) || ((int32_t)(h.last_seq - newest_seq) > 0))
        {
            found           = 1u;
            newest_seq      = h.last_seq;
            s_newest_sector = sector;
            s_newest_count  = h.count;
        }
    }

    if (found != 0u)
    {
        s_seq = newest_seq + 1u;

        /* 上一个扇区写满了，看看下一个扇区有没有掉电前的半截记录 */
        s_write_sector = (uint16_t)((s_newest_sector + 1u) % BB_SECTORS);
        s_write_offset = BB_DATA_OFFSET;
        bb_recover_partial(s_write_sector, newest_seq);
    }
    else
    {
        /* 新片子，或者第一次写就掉电 */
        bb_recover_partial(0u, 0u);
    }
}

static void bb_load_boot_count(void)
{
    bb_record_t r;
    uint32_t addr;

    s_boot_count = 1u;
    if (s_newest_count == 0u) return;

    addr = (uint32_t)s_newest_sector * BB_SECTOR_SIZE + BB_DATA_OFFSET
         + (uint32_t)(s_newest_count - 1u) * BB_REC_SIZE;
    w25q128_read(addr, (uint8_t *)&r, BB_REC_SIZE);

    if ((r.magic == BB_REC_MAGIC) &&
        (r.crc == bb_crc16((const uint8_t *)&r, 30u)))
    {
        s_boot_count = (uint16_t)(r.boot_count + 1u);
        if (s_boot_count == 0u) s_boot_count = 1u;
    }
}

static void bb_write_record(bb_record_t *r)
{
    uint32_t addr;

    if (s_ready == 0u) return;

    if (s_write_offset == BB_DATA_OFFSET)
    {
        w25q128_sector_erase((uint32_t)s_write_sector * BB_SECTOR_SIZE);
        s_sector_first_seq = s_seq;
    }

    r->seq        = s_seq++;
    r->boot_count = s_boot_count;
    r->crc        = bb_crc16((const uint8_t *)r, 30u);

    addr = (uint32_t)s_write_sector * BB_SECTOR_SIZE + s_write_offset;
    w25q128_page_program(addr, (const uint8_t *)r, BB_REC_SIZE);

    s_write_offset = (uint16_t)(s_write_offset + BB_REC_SIZE);

    if (s_write_offset >= BB_SECTOR_SIZE)
    {
        bb_write_sector_header(s_write_sector, s_sector_first_seq,
                               r->seq, BB_REC_PER_SECTOR);
        s_newest_sector = s_write_sector;
        s_newest_count  = BB_REC_PER_SECTOR;
        s_write_sector  = (uint16_t)((s_write_sector + 1u) % BB_SECTORS);
        s_write_offset  = BB_DATA_OFFSET;
    }
    else
    {
        s_newest_sector = s_write_sector;
        s_newest_count  = (uint16_t)((s_write_offset - BB_DATA_OFFSET) / BB_REC_SIZE);
    }
}

static void bb_write_boot(void)
{
    bb_record_t r;

    bb_make_record(&r, BB_EVT_BOOT, (uint8_t)sysmon_reset_cause(),
                   (uint16_t)sysmon_fault_task(), 0, 0, 0, 0, BB_SRC_NONE);
    bb_write_record(&r);
}

/* 从最新一条往前倒着读；只在黑匣子任务里调用，避免和写 Flash 抢 SPI */
static void bb_dump_records(uint16_t n)
{
    uint16_t sector;
    uint16_t count;
    uint16_t idx;
    uint32_t addr;
    bb_record_t r;
    bb_header_t h;
    char buf[128];

    if (s_ready == 0u)
    {
        usart1_puts("#BB not ready\r\n");
        return;
    }
    if (s_newest_count == 0u)
    {
        usart1_puts("#BB empty\r\n");
        return;
    }

    usart1_puts("#BB,seq,boot,uptime,type,level,bits,speed,coolant,roll,pitch,source\r\n");

    sector = s_newest_sector;
    count  = s_newest_count;
    idx    = (uint16_t)(count - 1u);

    while (n > 0u)
    {
        addr = (uint32_t)sector * BB_SECTOR_SIZE + BB_DATA_OFFSET
             + (uint32_t)idx * BB_REC_SIZE;

        w25q128_read(addr, (uint8_t *)&r, BB_REC_SIZE);
        if ((r.magic == BB_REC_MAGIC) &&
            (r.crc == bb_crc16((const uint8_t *)&r, 30u)))
        {
            sprintf(buf, "#BB,%lu,%u,%lu,%s,%u,%04X,%d,%d,%d,%d,%u\r\n",
                    (unsigned long)r.seq,
                    (unsigned int)r.boot_count,
                    (unsigned long)r.uptime_s,
                    bb_type_name(r.type),
                    (unsigned int)r.level,
                    (unsigned int)r.bits,
                    (int)r.speed_kmh,
                    (int)r.coolant_c,
                    (int)r.roll_d10,
                    (int)r.pitch_d10,
                    (unsigned int)r.source);
            usart1_puts(buf);
            n--;
        }

        if (idx == 0u)
        {
            if (sector == 0u) break;
            sector--;
            w25q128_read((uint32_t)sector * BB_SECTOR_SIZE, (uint8_t *)&h, 32u);
            if (bb_header_valid(&h, sector) == 0u) break;
            count = h.count;
            idx   = (uint16_t)(count - 1u);
        }
        else
        {
            idx--;
        }
    }

    sprintf(buf, "#BB,end,dropped=%lu\r\n", (unsigned long)s_dropped);
    usart1_puts(buf);
}

static void bb_console(const char *line, uint8_t len)
{
    uint8_t  i;
    uint16_t v = 0u;
    uint16_t n;

    if (len < 3u) return;
    if ((line[0] != '$') || (line[1] != 'B') || (line[2] != 'B')) return;

    i = 3u;
    while ((i < len) && (line[i] == ' ')) i++;
    while ((i < len) && (line[i] >= '0') && (line[i] <= '9'))
    {
        v = (uint16_t)(v * 10u + (uint16_t)(line[i] - '0'));
        i++;
    }

    n = (v == 0u) ? 20u : v;
    if (n > 200u) n = 200u;
    app_blackbox_dump(n);
}

static void blackbox_task(void *param)
{
    bb_record_t r;
    uint16_t dump_n;
    uint8_t reported = 0u;

    (void)param;

    for (;;)
    {
        if (s_ready == 0u)
        {
            if (w25q128_init() != 0u)
            {
                bb_scan();
                bb_load_boot_count();
                s_ready = 1u;
                bb_write_boot();
                usart1_puts("#BB ready\r\n");
            }
            else
            {
                if (reported == 0u)
                {
                    usart1_puts("#BB no flash\r\n");
                    reported = 1u;
                }
                vTaskDelay(pdMS_TO_TICKS(5000));
                continue;
            }
        }

        while (bb_queue_get(&r) != 0u)
        {
            bb_write_record(&r);
        }

        if (s_dump_req != 0u)
        {
            dump_n = s_dump_req;
            s_dump_req = 0u;
            bb_dump_records(dump_n);
        }

        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

void app_blackbox_start(void)
{
    usart1_set_cmd_hook(bb_console);
    xTaskCreate((TaskFunction_t)blackbox_task, "blackbox", 384, NULL, 1, NULL);
}

void app_blackbox_log_alarm(uint8_t level, uint16_t bits,
                            int16_t speed_kmh, int16_t coolant_c,
                            int16_t roll_d10, int16_t pitch_d10)
{
    bb_record_t r;

    bb_make_record(&r, BB_EVT_ALARM, level, bits,
                   speed_kmh, coolant_c, roll_d10, pitch_d10, BB_SRC_NONE);
    bb_queue_put(&r);
}

void app_blackbox_log_threshold(uint8_t source)
{
    bb_record_t r;

    bb_make_record(&r, BB_EVT_THRESHOLD, source, 0u,
                   app_alarm_speed_notice(),
                   app_alarm_coolant_notice(),
                   app_alarm_roll_notice(),
                   app_alarm_speed_warn(),
                   source);
    bb_queue_put(&r);
}

void app_blackbox_dump(uint16_t n)
{
    if (n == 0u) n = 20u;
    if (n > 200u) n = 200u;
    s_dump_req = n;
}
