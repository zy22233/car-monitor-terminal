#ifndef __LCD_FONT_CN_H
#define __LCD_FONT_CN_H

#include <stdint.h>

/* 16x16 汉字点阵，只收了界面用到的字。
 * 格式和主板 OLED 的 oled_font.c 相同：
 *   cp    = Unicode 码点
 *   data  = 32 字节，每行 2 字节（高 位在左），共 16 行，逐行取模、高位在前
 * 点阵由 tools 里的脚本用系统宋体（SimSun）16px 点阵生成，
 * 需要加字时把新字写进 APP/app_ui.c 的字符串，再重新生成。       */
typedef struct
{
    uint16_t cp;
    uint8_t  data[32];
} lcd_cn_glyph_t;

extern const lcd_cn_glyph_t lcd_font_cn[];
extern const uint16_t       lcd_font_cn_num;

#endif
