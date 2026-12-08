#include "lcd_text.h"
#include "lcd.h"
#include "font.h"
#include "lcd_font_cn.h"

/* "°"：例程字库只有 0x20~0x7E，这个符号自己补。
   格式和 asc2_1608 一样（列优先，每列 2 字节）：第 3~6 行、第 1~5 列的小圆圈 */
static const uint8_t s_deg_16[16] =
{
    0x00, 0x00, 0x0C, 0x00, 0x12, 0x00, 0x12, 0x00,
    0x12, 0x00, 0x0C, 0x00, 0x00, 0x00, 0x00, 0x00
};

/* 取一个 UTF-8 字符的码点，指针向后移过这个字符 */
static uint16_t utf8_next(const char **s)
{
    const uint8_t *p = (const uint8_t *)*s;
    uint16_t cp;

    if (p[0] == 0) return 0;
    if (p[0] < 0x80u)                { cp = p[0]; *s += 1; }
    else if ((p[0] & 0xE0u) == 0xC0u) { cp = (uint16_t)(((p[0] & 0x1Fu) << 6) | (p[1] & 0x3Fu)); *s += 2; }
    else if ((p[0] & 0xF0u) == 0xE0u) { cp = (uint16_t)(((p[0] & 0x0Fu) << 12) | ((p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu)); *s += 3; }
    else                              { cp = '?'; *s += 1; }
    return cp;
}

static const uint8_t *ascii_glyph(uint8_t ch, uint8_t size)
{
    if ((ch < 0x20u) || (ch > 0x7Eu)) ch = '?';

    if (size == 12u) return asc2_1206[ch - 0x20u];
    if (size == 16u) return asc2_1608[ch - 0x20u];
    if (size == 24u) return asc2_2412[ch - 0x20u];
    return 0;
}

static const uint8_t *cn_glyph(uint16_t cp)
{
    uint16_t n;

    for (n = 0; n < lcd_font_cn_num; n++)
    {
        if (lcd_font_cn[n].cp == cp) return lcd_font_cn[n].data;
    }
    return 0;
}

/* 画一行里连续的点：bits 的第 i 位 = 这一行左起第 i 个点（共 w 个）。
   先把连着的点并成一段，再用 LCD_Fill 一次画完，比逐点画快十几倍。 */
static void draw_row(uint16_t x, uint16_t y, uint32_t bits, uint8_t w,
                     uint8_t scale, uint16_t color)
{
    uint8_t i = 0;

    if (y >= lcddev.height) return;

    while (i < w)
    {
        uint8_t  j;
        uint16_t x0, x1;

        if (((bits >> i) & 1u) == 0u) { i++; continue; }
        j = i;
        while ((j + 1u < w) && (((bits >> (j + 1u)) & 1u) != 0u)) j++;

        x0 = (uint16_t)(x + (uint16_t)i * scale);
        x1 = (uint16_t)(x + (uint16_t)(j + 1u) * scale - 1u);
        if (x0 >= lcddev.width) return;
        if (x1 >= lcddev.width) x1 = (uint16_t)(lcddev.width - 1u);

        LCD_Fill(x0, y, x1, (uint16_t)(y + scale - 1u), color);
        i = (uint8_t)(j + 1u);
    }
}

/* 画一个列优先取模的 ASCII 字形（高 size 个点，宽 size/2 个点） */
static void draw_glyph(uint16_t x, uint16_t y, const uint8_t *g,
                       uint8_t size, uint8_t scale, uint16_t color)
{
    const uint8_t cols = (uint8_t)(size / 2u);
    const uint8_t bpc  = (uint8_t)(size / 8u);
    uint8_t r, c, k;

    for (r = 0; r < size; r++)
    {
        uint32_t bits = 0;

        for (c = 0; c < cols; c++)
        {
            if ((g[c * bpc + (r >> 3)] >> (7u - (r & 7u))) & 1u)
            {
                bits |= (1ul << c);
            }
        }
        for (k = 0; k < scale; k++)
        {
            draw_row(x, (uint16_t)(y + r * scale + k), bits, cols, scale, color);
        }
    }
}

/* 画一个 16x16 的汉字，逐行取模、每行 2 字节、高位在左 */
static void draw_cn(uint16_t x, uint16_t y, uint16_t cp, uint8_t scale, uint16_t color)
{
    const uint8_t *d = cn_glyph(cp);
    uint8_t r, i, k;

    if (d == 0)                     /* 字库里没有：画一个空框 */
    {
        POINT_COLOR = color;
        LCD_DrawRectangle(x, y,
                          (uint16_t)(x + 16u * scale - 1u),
                          (uint16_t)(y + 16u * scale - 1u));
        return;
    }

    for (r = 0; r < 16u; r++)
    {
        uint32_t bits = 0;

        for (i = 0; i < 8u; i++)
        {
            if ((d[r * 2u] >> (7u - i)) & 1u)      bits |= (1ul << i);
            if ((d[r * 2u + 1u] >> (7u - i)) & 1u) bits |= (1ul << (i + 8u));
        }
        for (k = 0; k < scale; k++)
        {
            draw_row(x, (uint16_t)(y + r * scale + k), bits, 16u, scale, color);
        }
    }
}

/* 一个字符的宽度 */
static uint16_t char_width(uint16_t cp, uint8_t size, uint8_t scale)
{
    if (cp < 0x80u) return (uint16_t)((size / 2u) * scale);
    return (uint16_t)(16u * scale);           /* 汉字和 "°" 都按 16 号字处理 */
}

uint16_t lcd_text_width(const char *utf8, uint8_t size, uint8_t scale)
{
    uint16_t cp;
    uint16_t w = 0;

    if (utf8 == 0) return 0;
    while ((cp = utf8_next(&utf8)) != 0u)
    {
        w = (uint16_t)(w + char_width(cp, size, scale));
    }
    return w;
}

uint16_t lcd_text_draw(uint16_t x, uint16_t y, const char *utf8,
                       uint8_t size, uint8_t scale, uint16_t color)
{
    uint16_t cp;

    if (utf8 == 0) return x;
    if ((scale == 0u) || (scale > 3u)) return x;

    while ((cp = utf8_next(&utf8)) != 0u)
    {
        if (cp < 0x80u)
        {
            const uint8_t *g = ascii_glyph((uint8_t)cp, size);

            if (g != 0) draw_glyph(x, y, g, size, scale, color);
        }
        else if (cp == 0xB0u)       /* ° */
        {
            draw_glyph(x, y, s_deg_16, 16u, scale, color);
        }
        else
        {
            draw_cn(x, y, cp, scale, color);
        }
        x = (uint16_t)(x + char_width(cp, size, scale));
    }
    return x;
}

void lcd_text_box(uint16_t x, uint16_t y, uint16_t w, const char *utf8,
                  uint8_t size, uint8_t scale, uint16_t fg, uint16_t bg)
{
    const uint16_t h = (uint16_t)(size * scale);

    if (w == 0u) w = lcd_text_width(utf8, size, scale);
    if ((w != 0u) && (h != 0u))
    {
        LCD_Fill(x, y, (uint16_t)(x + w - 1u), (uint16_t)(y + h - 1u), bg);
    }
    (void)lcd_text_draw(x, y, utf8, size, scale, fg);
}
