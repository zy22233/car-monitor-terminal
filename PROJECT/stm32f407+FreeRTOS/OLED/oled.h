#ifndef __OLED_H
#define __OLED_H

#include "stm32f4xx.h"

/* ============================ 配置 ============================ */
/* 控制器类型: 0 = SSD1306(128x64)   1 = SH1106(132 列, 偏移 2 列) */
#define OLED_CTRL_SH1106      0

#define OLED_WIDTH            128
#define OLED_HEIGHT           64
#define OLED_I2C_ADDR         0x78      /* 0x3C << 1 */

/* 软件 I2C 引脚：板上 OLED 座 = PB8(SCL) / PB9(SDA)  (与例程一致) */
#define OLED_SCL_PORT         GPIOB
#define OLED_SCL_PIN          GPIO_Pin_8
#define OLED_SDA_PORT         GPIOB
#define OLED_SDA_PIN          GPIO_Pin_9
#define OLED_I2C_DELAY_US     2         /* 半周期, ~200kHz */

/* ============================== 接口 ============================== */
uint8_t oled_init(void);              /* 0 = 正常 */
uint8_t oled_init_ctrl(uint8_t sh1106); /* 强制指定控制器类型, 0 = 正常 */

void oled_clear(void);
void oled_draw_pixel(uint8_t x, uint8_t y, uint8_t on);
void oled_draw_hline(uint8_t x, uint8_t y, uint8_t w, uint8_t on);
void oled_draw_rect(uint8_t x, uint8_t y, uint8_t w, uint8_t h, uint8_t on);
void oled_draw_text(uint8_t x, uint8_t y, const char *utf8);
void oled_refresh(void);

int  oled_lock(uint32_t timeout_ms);
void oled_unlock(void);
void oled_bus_recover(void);
void oled_bus_init(void);

uint8_t oled_ping(void);              /* 1 = 从机应答 */
uint8_t oled_is_ready(void);

/* 扫描 I2C 总线 0x08..0x77，返回应答的设备数量 */
uint8_t oled_scan(void);

#endif
