#include "oled.h"
#include "oled_font.h"
#include "delay.h"
#include "FreeRTOS.h"
#include "semphr.h"
#include "iic.h"
#include <string.h>

/* ============================== 状态 ============================== */
static uint8_t  s_buf[OLED_HEIGHT / 8][OLED_WIDTH];
static uint8_t  s_ready  = 0;      /* 1 = 从机已应答 */
static uint8_t  s_inited = 0;      /* 1 = 初始化序列已发送 */
static uint8_t  s_addr   = OLED_I2C_ADDR;
static uint8_t  s_sh1106 = OLED_CTRL_SH1106;

/* I2C 底层统一在 iic.c（OLED 和 MPU6050/EEPROM 共用 PB8/PB9） */
#define i2c_start()        iic_start()
#define i2c_stop()         iic_stop()
#define i2c_write_byte(b)  iic_write_byte(b)

static void oled_write(uint8_t ctrl, const uint8_t *data, uint16_t len)
{
    uint16_t i;
    i2c_start();
    i2c_write_byte(s_addr);
    i2c_write_byte(ctrl);
    for (i = 0; i < len; i++)
    {
        i2c_write_byte(data[i]);
    }
    i2c_stop();
}

static void oled_cmd(uint8_t cmd)
{
    oled_write(0x00, &cmd, 1);
}

void oled_bus_init(void)
{
    iic_init();
}

void oled_bus_recover(void)
{
    iic_bus_recover();
}

uint8_t oled_ping(void)
{
    uint8_t ack;
    i2c_start();
    ack = i2c_write_byte(s_addr);
    i2c_stop();
    return (ack == 0) ? 1 : 0;
}

/* 尝试 0x3C 和 0x3D，保留有应答的那个 */
static uint8_t oled_probe_addr(void)
{
    s_addr = 0x78;
    if (oled_ping()) return 1;
    s_addr = 0x7A;
    if (oled_ping()) return 1;
    s_addr = 0x78;
    return 0;
}

/* 统计总线上的设备数量（用于诊断） */
uint8_t oled_scan(void)
{
    uint8_t addr, n = 0;

    oled_bus_init();
    for (addr = 0x08; addr < 0x78; addr++)
    {
        i2c_start();
        if (i2c_write_byte((uint8_t)(addr << 1)) == 0) n++;
        i2c_stop();
    }
    return n;
}

int oled_lock(uint32_t timeout_ms)
{
    return iic_lock(timeout_ms);
}

void oled_unlock(void)
{
    iic_unlock();
}

uint8_t oled_is_ready(void)
{
    return s_ready;
}

/* ============================== 初始化 ============================== */
static void oled_hw_init(uint8_t sh1106)
{
    oled_cmd(0xAE);
    oled_cmd(0xD5); oled_cmd(0x80);
    oled_cmd(0xA8); oled_cmd(0x3F);
    oled_cmd(0xD3); oled_cmd(0x00);
    oled_cmd(0x40);

    if (sh1106)
    {
        oled_cmd(0xAD); oled_cmd(0x8B);   /* SH1106 打开 DC-DC */
        /* SH1106 没有 0x20 寻址命令，只支持页寻址，这里不需要发 */
    }
    else
    {
        oled_cmd(0x8D); oled_cmd(0x14);   /* SSD1306 电荷泵 */
        /* SSD1306 不发 0x20 寻址模式，保持默认页寻址即可 */
    }

    oled_cmd(0xA1);
    oled_cmd(0xC8);
    oled_cmd(0xDA); oled_cmd(sh1106 ? 0x12 : 0x12);
    oled_cmd(0x81); oled_cmd(0xCF);
    oled_cmd(0xD9); oled_cmd(sh1106 ? 0x22 : 0xF1);
    oled_cmd(0xDB); oled_cmd(sh1106 ? 0x35 : 0x30);
    oled_cmd(0xA4);
    oled_cmd(0xA6);
    oled_cmd(0xAF);
}

uint8_t oled_init_ctrl(uint8_t sh1106)
{
    s_sh1106 = sh1106;

    oled_bus_init();
    delay_ms(50);

    /* 整个控制器初始化过程中一直持有总线互斥锁。开机时传感器任务会在
       同一条软件 I2C 总线上执行 mpu6050_init()，而 oled_ping / oled_cmd
       是不加锁的原始传输——没有这把锁，两路命令流会在字节中间相互穿插，
       控制器配置被打乱，屏幕显示乱码，直到下一次重新初始化才恢复。       */
    oled_lock(200);

    if (oled_probe_addr() == 0)
    {
        s_ready = 0;                       /* 没有设备应答，仍继续尝试 */
    }
    else
    {
        s_ready = 1;
    }

    oled_bus_recover();
    oled_hw_init(s_sh1106);

    oled_unlock();
    s_inited = 1;

    /* 自检画面：能看到画面说明接线和控制器正常 */
    oled_clear();
    oled_draw_rect(0, 0, OLED_WIDTH, OLED_HEIGHT, 1);
    oled_draw_text(24, 24, "SELFTEST");
    oled_refresh();

    return (s_ready ? 0 : 1);
}

uint8_t oled_init(void)
{
    return oled_init_ctrl(OLED_CTRL_SH1106);
}

/* ============================== 绘制 ============================== */
void oled_clear(void)
{
    memset(s_buf, 0x00, sizeof(s_buf));
}

void oled_draw_pixel(uint8_t x, uint8_t y, uint8_t on)
{
    if (x >= OLED_WIDTH || y >= OLED_HEIGHT) return;
    if (on) s_buf[y >> 3][x] |=  (uint8_t)(1u << (y & 7));
    else    s_buf[y >> 3][x] &= (uint8_t)~(1u << (y & 7));
}

void oled_draw_hline(uint8_t x, uint8_t y, uint8_t w, uint8_t on)
{
    uint8_t i;
    for (i = 0; i < w; i++) oled_draw_pixel((uint8_t)(x + i), y, on);
}

void oled_draw_rect(uint8_t x, uint8_t y, uint8_t w, uint8_t h, uint8_t on)
{
    uint8_t i;
    if (w == 0 || h == 0) return;
    for (i = 0; i < w; i++)
    {
        oled_draw_pixel((uint8_t)(x + i), y, on);
        oled_draw_pixel((uint8_t)(x + i), (uint8_t)(y + h - 1), on);
    }
    for (i = 0; i < h; i++)
    {
        oled_draw_pixel(x, (uint8_t)(y + i), on);
        oled_draw_pixel((uint8_t)(x + w - 1), (uint8_t)(y + i), on);
    }
}

static void draw_ascii(uint8_t x, uint8_t y, char c)
{
    const uint8_t *p;
    uint8_t i, bit;

    if (c < 0x20 || c > 0x7E) c = '?';
    p = oled_font_ascii[(uint8_t)c - 0x20];

    for (i = 0; i < 8; i++)
    {
        for (bit = 0; bit < 8; bit++)
        {
            oled_draw_pixel((uint8_t)(x + i), (uint8_t)(y + bit), (p[i] >> bit) & 1);
        }
    }
    for (i = 0; i < 8; i++)
    {
        for (bit = 0; bit < 8; bit++)
        {
            oled_draw_pixel((uint8_t)(x + i), (uint8_t)(y + 8 + bit), (p[8 + i] >> bit) & 1);
        }
    }
}

static uint8_t draw_cn(uint8_t x, uint8_t y, uint16_t cp)
{
    uint16_t n;
    uint8_t r, i;

    for (n = 0; n < oled_font_cn_num; n++)
    {
        if (oled_font_cn[n].cp != cp) continue;
        for (r = 0; r < 16; r++)
        {
            uint8_t lo = oled_font_cn[n].data[r * 2];
            uint8_t hi = oled_font_cn[n].data[r * 2 + 1];
            for (i = 0; i < 8; i++)
            {
                oled_draw_pixel((uint8_t)(x + i),     (uint8_t)(y + r), (lo >> (7 - i)) & 1);
                oled_draw_pixel((uint8_t)(x + 8 + i), (uint8_t)(y + r), (hi >> (7 - i)) & 1);
            }
        }
        return 1;
    }
    oled_draw_rect(x, y, 16, 16, 1);   /* 缺字标记 */
    return 0;
}

static uint16_t utf8_next(const char **s)
{
    const uint8_t *p = (const uint8_t *)*s;
    uint16_t cp;

    if (*p == 0) return 0;
    if (*p < 0x80)                { cp = *p; *s += 1; }
    else if ((*p & 0xE0) == 0xC0) { cp = (uint16_t)((p[0] & 0x1F) << 6) | (p[1] & 0x3F); *s += 2; }
    else if ((*p & 0xF0) == 0xE0) { cp = (uint16_t)((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F); *s += 3; }
    else                          { cp = '?'; *s += 1; }
    return cp;
}

void oled_draw_text(uint8_t x, uint8_t y, const char *utf8)
{
    uint16_t cp;

    if (utf8 == NULL) return;
    while ((cp = utf8_next(&utf8)) != 0)
    {
        if (cp < 0x80)
        {
            if (x > OLED_WIDTH - 8) break;
            draw_ascii(x, y, (char)cp);
            x = (uint8_t)(x + 8);
        }
        else
        {
            if (x > OLED_WIDTH - 16) break;
            draw_cn(x, y, cp);
            x = (uint8_t)(x + 16);
        }
    }
}

/* ============================= 刷新 ============================= */
void oled_refresh(void)
{
    uint8_t page, cmd[3];
    uint8_t offset = s_sh1106 ? 2 : 0;

    if (!s_inited) return;
    if (!oled_lock(100)) return;

    for (page = 0; page < OLED_HEIGHT / 8; page++)
    {
        cmd[0] = (uint8_t)(0xB0 | page);
        cmd[1] = (uint8_t)(0x00 | (offset & 0x0F));
        cmd[2] = (uint8_t)(0x10 | ((offset >> 4) & 0x0F));
        oled_write(0x00, cmd, 3);
        oled_write(0x40, s_buf[page], OLED_WIDTH);
    }
    oled_unlock();
}
