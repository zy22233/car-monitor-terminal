/*
 * 软件模拟 IIC（I2C）总线驱动
 * ---------------------------------------------------------------
 * 引脚：SCL = PB8，SDA = PB9（见 iic.h）
 * 方式：不用 STM32 硬件 I2C 外设，直接用 GPIO 翻转电平"手搓"时序，
 *       所以叫 bit-banging（位模拟）。
 * 配置：开漏输出(OD) + 上拉。开漏的好处是总线可以被从机拉低——
 *       主机释放 SDA（写 1）后，从机才能在第 9 个时钟给出 ACK 低电平；
 *       多个设备共用总线时也不会出现推挽输出对撞。
 * 速率：每个"半周期"延时 IIC_DELAY_US(2us)，完整位周期约 4us，
 *       即 SCL 约 250kHz，属于标准/快速模式之间。
 * 保护：用 FreeRTOS 互斥信号量锁住总线，防止多个任务同时操作导致时序错乱。
 */
#include "iic.h"
#include "delay.h"
#include "FreeRTOS.h"
#include "semphr.h"

/* IIC 总线互斥锁句柄；NULL 表示还没初始化 */
static SemaphoreHandle_t s_lock = NULL;

/* 底层电平操作宏：把 GPIO 操作包装成 SCL_H/L、SDA_H/L 这种"信号名" */
#define SCL_H()   GPIO_WriteBit(IIC_SCL_PORT, IIC_SCL_PIN, Bit_SET)    // PB8 拉高（释放时钟线）
#define SCL_L()   GPIO_WriteBit(IIC_SCL_PORT, IIC_SCL_PIN, Bit_RESET)  // PB8 拉低
#define SDA_H()   GPIO_WriteBit(IIC_SDA_PORT, IIC_SDA_PIN, Bit_SET)    // PB9 拉高（释放数据线，此时可读取从机电平）
#define SDA_L()   GPIO_WriteBit(IIC_SDA_PORT, IIC_SDA_PIN, Bit_RESET)  // PB9 拉低
#define SDA_IN()  GPIO_ReadInputDataBit(IIC_SDA_PORT, IIC_SDA_PIN)     // 读取pb9 电平状态
/* 注：因为配置成开漏，即使引脚处于"输出模式"，写 1 后读输入寄存器
   依然能读到从机拉低的电平，所以不需要动态切换 GPIO 输入/输出模式。 */

/* 半个 SCL 周期的延时：时序里的"等待信号稳定" */
static void dly(void)
{
    delay_us(IIC_DELAY_US);//延时2us
}

//iic初始化：配置引脚 + 创建互斥锁，总线置于空闲状态（SCL/SDA 都为高）
void iic_init(void)
{
    GPIO_InitTypeDef gpio;

    /* 互斥锁只创建一次（幂等，重复调用 iic_init 不会重复创建） */
    if (s_lock == NULL)
    {
        s_lock = xSemaphoreCreateMutex();
    }

    /* PB8/PB9 属于 GPIOB，先开时钟，否则配置不生效 */
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOB, ENABLE);

    GPIO_StructInit(&gpio);                       // 结构体先填默认值，避免未初始化字段
    gpio.GPIO_Pin   = IIC_SCL_PIN | IIC_SDA_PIN;  // 一次配置两个引脚
    gpio.GPIO_Mode  = GPIO_Mode_OUT;//输出模式
    gpio.GPIO_OType = GPIO_OType_OD;//开漏输出（关键：从机才能拉低 SDA 回 ACK）
    gpio.GPIO_PuPd  = GPIO_PuPd_UP;//上拉（开漏必须上拉，空闲时线才为高）
    gpio.GPIO_Speed = GPIO_Speed_25MHz;
    GPIO_Init(IIC_SCL_PORT, &gpio);

    SCL_H();//SCL 拉高
    SDA_H();//SDA 拉高  —— 空闲态：两根线都是高电平
}

//iic 总线恢复：从机"卡死"（例如复位中途一直把 SDA 拉低）时用来救总线
void iic_bus_recover(void)
{
    uint8_t i;

    SDA_H();                       // 先释放数据线
    /* 手动打 9 个 SCL 脉冲，把从机残留的 ACK/数据位"时钟"出去，
       让状态机走完当前字节，从机有机会放开 SDA */
    for (i = 0; i < 9; i++)
    {
        SCL_L(); delay_us(2);      // 低半周期
        SCL_H(); delay_us(2);      // 高半周期（上升沿：从机采样/推进状态）
    }
    iic_stop();                    // 最后补一个停止信号，明确结束本次传输
}
//起始信号 START：SCL 为高时，SDA 出现下降沿（唯一合法的起始条件）
void iic_start(void)
{
    SDA_H(); SCL_H(); dly();       // 先保证两线都处于空闲高电平
    SDA_L(); dly();                // SCL 高期间拉低 SDA => 起始
    SCL_L(); dly();                // 时钟拉低：之后才允许 SDA 变化（传数据位）
}
//停止信号 STOP：SCL 为高时，SDA 出现上升沿（唯一合法的停止条件）
void iic_stop(void)
{
    SCL_L(); SDA_L(); dly();       // 先把时钟拉低，允许改变 SDA
    SCL_H(); dly();                // 时钟拉高
    SDA_H(); dly();                // SCL 高期间释放 SDA => 停止，总线回到空闲
}

//写一个字节（主机 -> 从机），MSB 先发；返回值 = 从机第 9 个时钟给的 ACK 位
uint8_t iic_write_byte(uint8_t byte)
{
    uint8_t i, ack;

    for (i = 0; i < 8; i++)
    {
        /* SCL 为低时才能改变 SDA：取最高位放到数据线上 */
        if (byte & 0x80) SDA_H();//最高位先发  sda电平拉高
        else SDA_L();//否则 sda电平拉低
        byte <<= 1;//左移1位（把下一位挪到最高位）注意：<< 是左移，不是右移
        dly();                     // 等待 SDA 电平稳定
        SCL_H(); dly();//scl拉高 上升沿采集数据
        SCL_L(); dly();//scl拉低 等待接受下一位
    }
    //进入ack时隙：第 9 个时钟，主机释放 SDA，由从机拉低表示应答
    SDA_H();
    dly();
    SCL_H(); dly();                // 上升沿后从机输出 ACK
    ack = SDA_IN(); //读取 ack 信号，0 = ACK（成功），1 = NACK（无设备/出错）
    SCL_L(); dly();                // 拉低时钟，结束第 9 位
    return ack;
}

//读取一个字节（从机 -> 主机），MSB 先收；ack 参数决定第 9 个时钟主机是否应答
uint8_t iic_read_byte(uint8_t ack)
{
    uint8_t i, data = 0;

    SDA_H();                       // 释放 SDA，让从机驱动数据线（主机只"看"不"写"）
    for (i = 0; i < 8; i++)
    {
        dly();
        SCL_H(); dly();            // 时钟拉高、数据稳定，此时采样
        data <<= 1;                // 先收到的位是高位
        if (SDA_IN()) data |= 1;   // 读到 1 就置最低位
        SCL_L();                   // 拉低时钟，从机准备下一位
    }
    /* 第 9 个时钟由主机应答：拉低 SDA = ACK（继续读下一字节），
       保持高 = NACK（最后一字节，告诉从机不用再发了） */
    if (ack) SDA_L(); else SDA_H();
    dly();
    SCL_H(); dly();                // 从机在这个时钟沿读取主机的 ACK/NACK
    SCL_L(); dly();
    SDA_H();                       // 释放数据线
    return data;
}

/* 往从机寄存器写一个字节：START -> 设备地址(W) -> 寄存器地址 -> 数据 -> STOP
   返回 0 = 正常；1 = 没拿到总线锁；2/3/4 = 对应阶段收到 NACK */
uint8_t iic_write_reg(uint8_t dev, uint8_t reg, uint8_t val)
{
    uint8_t err = 0;

    if (!iic_lock(200)) return 1;             // 最多等 200ms，拿不到锁就放弃
    iic_start();
    if (iic_write_byte(dev) != 0) err = 1;    // 寻址从机（dev 为写地址，最低位 0）
    if (!err && iic_write_byte(reg) != 0) err = 2; // 指定要写的寄存器地址
    if (!err && iic_write_byte(val) != 0) err = 3; // 写入数据
    iic_stop();                                // 无论成功失败都要 STOP，避免总线挂死
    iic_unlock();                              // 一定记得释放锁
    return err;
}

/* 从从机连续读 len 个字节：START -> 设备地址(W) -> 寄存器地址
   -> 重复 START -> 设备地址(R) -> 读 len 字节（最后一字节 NACK）-> STOP
   返回 0 = 正常；1 = 没拿到总线锁；2/3/4 = 对应阶段收到 NACK */
uint8_t iic_read_regs(uint8_t dev, uint8_t reg, uint8_t *buf, uint16_t len)
{
    uint16_t i;
    uint8_t err = 0;

    if (!iic_lock(200)) return 1;
    iic_start();
    if (iic_write_byte(dev) != 0) err = 1;    // 先按"写"寻址
    if (!err && iic_write_byte(reg) != 0) err = 2; // 告诉从机要读哪个寄存器（dummy write）

    if (!err)
    {
        /* 重复起始信号 Repeated START：不释放总线，直接再发一次起始，
           用来切换读写方向，期间不让别的主机插进来 */
        iic_start();
        /* dev | 0x01：把最低位置 1，变成读地址 */
        if (iic_write_byte((uint8_t)(dev | 0x01)) != 0) err = 3;
        for (i = 0; i < len && !err; i++)
        {
            /* 除了最后一个字节都回 ACK，最后一个回 NACK，让从机结束发送 */
            buf[i] = iic_read_byte((uint8_t)(i + 1 < len));
        }
    }
    iic_stop();
    iic_unlock();
    return err;
}

/* 获取总线锁：返回 1 = 拿到（可以继续操作），0 = 超时失败
   注：若互斥锁还没创建（s_lock == NULL）也返回 1，相当于"不加锁裸跑" */
int iic_lock(uint32_t timeout_ms)
{
    if (s_lock == NULL) return 1;
    return (xSemaphoreTake(s_lock, pdMS_TO_TICKS(timeout_ms)) == pdTRUE) ? 1 : 0;
    /* pdMS_TO_TICKS 把毫秒换算成 FreeRTOS 的 tick 数 */
}

void iic_unlock(void)
{
    if (s_lock != NULL) xSemaphoreGive(s_lock); // 归还互斥锁，让等待的任务可以继续
}
