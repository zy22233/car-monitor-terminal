#ifndef __OLED_FONT_H
#define __OLED_FONT_H
#include "stm32f4xx.h"

/* 8x16 ASCII, 0x20~0x7E, 每字符 16 字节(上8列 + 下8列) */
extern const uint8_t oled_font_ascii[95][16];

/* 16x16 汉字表 */
typedef struct {
    uint16_t cp;        /* Unicode 码点 */
    uint8_t  data[32];  /* 每行 2 字节: 左8列, 右8列 */
} oled_cn_glyph_t;

extern const oled_cn_glyph_t oled_font_cn[];
extern const uint16_t        oled_font_cn_num;

#endif
