#ifndef __W25Q128_H
#define __W25Q128_H

#include "stm32f4xx.h"

/* 板载 W25Q128（16 MB）SPI Flash，接线固定：
 *   PB3  = SPI1_SCK
 *   PB4  = SPI1_MISO
 *   PB5  = SPI1_MOSI
 *   PB14 = /CS
 *
 * 注意：PB3/PB4 复位后是 JTAG 引脚（JTDO/JNTRST），本驱动把它们
 * 切到 SPI1 AF5；调试请用 SWD（PA13/PA14），不要接 JTAG。
 */

#define W25Q128_SECTOR_SIZE   4096u
#define W25Q128_PAGE_SIZE     256u
#define W25Q128_TOTAL_SIZE    (16u * 1024u * 1024u)

/* 初始化 GPIO/SPI1 并读 ID；1 = 识别到 W25Q128 */
uint8_t  w25q128_init(void);

/* 0x90 命令读出的厂商+设备 ID，正常是 0xEF17 */
uint16_t w25q128_read_id(void);

/* 任意长度读取（内部按字节搬，长度不要超过剩余容量） */
void     w25q128_read(uint32_t addr, uint8_t *buf, uint16_t len);

/* 页内写，addr 必须 256 字节对齐范围内的同一页，len <= 256 */
void     w25q128_page_program(uint32_t addr, const uint8_t *buf, uint16_t len);

/* 4 KB 扇区擦除 */
void     w25q128_sector_erase(uint32_t addr);

/* 轮询 BUSY 位；1 = 空闲，0 = 超时 */
uint8_t  w25q128_wait_ready(uint32_t timeout_ms);

#endif
