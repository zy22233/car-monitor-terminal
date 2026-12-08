#ifndef __LCD_TEXT_H
#define __LCD_TEXT_H

#include <stdint.h>

/* LCD 文字层：建立在 lcd.c（正点原子驱动）之上
 *
 *   ASCII   用例程的 12 / 16 / 24 号字库，可以放大 1~3 倍
 *   汉字    用 lcd_font_cn.c 里的 16x16 点阵，同样可以放大
 *   "°"     例程字库没有，这里自己补了一个 8x16 的
 *
 * 输入是 UTF-8 字符串，一个函数就能画中英文混排，例如
 * lcd_text_draw(10, 10, "\xE5\x86\xB7\xE5\x8D\xB4\xE6\xB6\xB2 85\xC2\xB0""C", 16, 1, WHITE)。
 * 注意：汉字在源码里要写成 \xNN 转义，不能直接写（原因见 APP/app_ui.c 的"文字"一节）。
 * 字库里没有的汉字画成一个空框，一眼就能看出缺字。
 *
 * 所有函数只画前景色，不铺底色：要覆盖旧内容，先用 lcd_text_box()。 */

/* 画一行文字，返回画完后的 x */
uint16_t lcd_text_draw(uint16_t x, uint16_t y, const char *utf8,
                       uint8_t size, uint8_t scale, uint16_t color);

/* 这行文字画出来有多宽 */
uint16_t lcd_text_width(const char *utf8, uint8_t size, uint8_t scale);

/* 先用 bg 刷掉一块宽 w 的区域（高度 = 字库高度 × scale），再写文字。
   w = 0 表示按文字宽度铺。数值每次都是固定位数时，用固定 w 最省事。 */
void     lcd_text_box(uint16_t x, uint16_t y, uint16_t w, const char *utf8,
                      uint8_t size, uint8_t scale, uint16_t fg, uint16_t bg);

#endif
