#include "w25q128.h"
#include "delay.h"

#define W25Q_CS_LOW()    GPIO_ResetBits(GPIOB, GPIO_Pin_14)
#define W25Q_CS_HIGH()   GPIO_SetBits(GPIOB, GPIO_Pin_14)

/* 寄存器级 SPI1，和 can1.c 一样不依赖 SPL 的 SPI 组件。
 * APB2 = 84 MHz，BR=010 -> 84/8 = 10.5 MHz。 */
static uint8_t spi_xfer(uint8_t byte)
{
    uint32_t guard;

    guard = 0;
    while (((SPI1->SR & SPI_SR_TXE) == 0u) && (++guard < 100000u)) { }
    SPI1->DR = byte;

    guard = 0;
    while (((SPI1->SR & SPI_SR_RXNE) == 0u) && (++guard < 100000u)) { }
    return (uint8_t)SPI1->DR;
}

static uint8_t w25q_status(void)
{
    uint8_t v;

    W25Q_CS_LOW();
    (void)spi_xfer(0x05u);          /* 读状态寄存器 1 */
    v = spi_xfer(0xFFu);
    W25Q_CS_HIGH();
    return v;
}

uint16_t w25q128_read_id(void)
{
    uint16_t id;

    W25Q_CS_LOW();
    (void)spi_xfer(0x90u);          /* 读厂商/设备 ID */
    (void)spi_xfer(0x00u);
    (void)spi_xfer(0x00u);
    (void)spi_xfer(0x00u);
    id  = (uint16_t)((uint16_t)spi_xfer(0xFFu) << 8);
    id |= (uint16_t)spi_xfer(0xFFu);
    W25Q_CS_HIGH();
    return id;
}

uint8_t w25q128_init(void)
{
    GPIO_InitTypeDef gpio;
    uint16_t id;

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOB, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_SPI1, ENABLE);

    /* PB3/PB4 复位后是 JTAG 引脚；这里改成 SPI1 AF5。
       调试请用 SWD（PA13/PA14），不要用 JTAG。 */
    GPIO_PinAFConfig(GPIOB, GPIO_PinSource3, GPIO_AF_SPI1);
    GPIO_PinAFConfig(GPIOB, GPIO_PinSource4, GPIO_AF_SPI1);
    GPIO_PinAFConfig(GPIOB, GPIO_PinSource5, GPIO_AF_SPI1);

    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin   = GPIO_Pin_3 | GPIO_Pin_4 | GPIO_Pin_5;
    gpio.GPIO_Mode  = GPIO_Mode_AF;
    gpio.GPIO_OType = GPIO_OType_PP;
    gpio.GPIO_PuPd  = GPIO_PuPd_UP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOB, &gpio);

    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin   = GPIO_Pin_14;
    gpio.GPIO_Mode  = GPIO_Mode_OUT;
    gpio.GPIO_OType = GPIO_OType_PP;
    gpio.GPIO_PuPd  = GPIO_PuPd_UP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOB, &gpio);
    W25Q_CS_HIGH();

    /* SPI1：主机模式，模式 0，8 位，软件 NSS，10.5 MHz */
    SPI1->CR1 = 0u;
    SPI1->CR2 = 0u;
    SPI1->CR1 = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI
              | SPI_CR1_BR_1 | SPI_CR1_SPE;

    delay_ms(10);                   /* tPUW：上电等待稳定 */

    id = w25q128_read_id();
    if ((id == 0xEF17u) || (id == 0xEF18u))
    {
        return 1u;
    }
    return 0u;
}

void w25q128_read(uint32_t addr, uint8_t *buf, uint16_t len)
{
    uint16_t i;

    W25Q_CS_LOW();
    (void)spi_xfer(0x03u);          /* 读数据 */
    (void)spi_xfer((uint8_t)(addr >> 16));
    (void)spi_xfer((uint8_t)(addr >> 8));
    (void)spi_xfer((uint8_t)addr);
    for (i = 0; i < len; i++)
    {
        buf[i] = spi_xfer(0xFFu);
    }
    W25Q_CS_HIGH();
}

uint8_t w25q128_wait_ready(uint32_t timeout_ms)
{
    uint32_t t;

    for (t = 0; t < timeout_ms; t++)
    {
        if ((w25q_status() & 0x01u) == 0u) return 1u;
        delay_ms(1);
    }
    return 0u;
}

static void w25q_write_enable(void)
{
    W25Q_CS_LOW();
    (void)spi_xfer(0x06u);
    W25Q_CS_HIGH();
}

void w25q128_page_program(uint32_t addr, const uint8_t *buf, uint16_t len)
{
    uint16_t i;

    if ((len == 0u) || (len > W25Q128_PAGE_SIZE)) return;

    w25q_write_enable();
    W25Q_CS_LOW();
    (void)spi_xfer(0x02u);          /* 页编程 */
    (void)spi_xfer((uint8_t)(addr >> 16));
    (void)spi_xfer((uint8_t)(addr >> 8));
    (void)spi_xfer((uint8_t)addr);
    for (i = 0; i < len; i++)
    {
        (void)spi_xfer(buf[i]);
    }
    W25Q_CS_HIGH();

    (void)w25q128_wait_ready(100u);
}

void w25q128_sector_erase(uint32_t addr)
{
    w25q_write_enable();
    W25Q_CS_LOW();
    (void)spi_xfer(0x20u);          /* 4 KB 扇区擦除 */
    (void)spi_xfer((uint8_t)(addr >> 16));
    (void)spi_xfer((uint8_t)(addr >> 8));
    (void)spi_xfer((uint8_t)addr);
    W25Q_CS_HIGH();

    (void)w25q128_wait_ready(1000u);
}
