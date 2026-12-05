#include "dht11.h"
#include "delay.h"
#include "FreeRTOS.h"
#include "task.h"

/* 单总线时序对微秒级要求很严：40 位的突发数据是在关中断的情况下
   读取的（约 4-5 ms），每 2 s 才读一次，所以这样没问题。            */

static void dht_set_mode(GPIOMode_TypeDef mode)
{
    GPIO_InitTypeDef g;

    GPIO_StructInit(&g);
    g.GPIO_Pin   = DHT11_PIN;
    g.GPIO_Mode  = mode;
    g.GPIO_OType = GPIO_OType_PP;
    g.GPIO_PuPd  = GPIO_PuPd_UP;
    g.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(DHT11_PORT, &g);
}

void dht11_init(void)
{
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOG, ENABLE);

    dht_set_mode(GPIO_Mode_OUT);
    GPIO_WriteBit(DHT11_PORT, DHT11_PIN, Bit_SET);   /* 空闲时拉高 */
}

/* 等待电平离开 'level'，超时单位为 us；0 = 在超时前已离开 */
static int8_t dht_wait_level(uint8_t level, uint16_t timeout_us)
{
    uint16_t n = 0;

    while (GPIO_ReadInputDataBit(DHT11_PORT, DHT11_PIN) == level)
    {
        if (++n > timeout_us) return -1;
        delay_us(1);
    }
    return 0;
}

/* 调用时已关中断，且总线已释放 */
static int8_t dht_read_bits(uint8_t buf[5])
{
    uint8_t i, j, b;

    if (dht_wait_level(1, 200) != 0) return -1;   /* 响应：高 -> 低        */
    if (dht_wait_level(0, 120) != 0) return -2;   /* 低电平约 80us         */
    if (dht_wait_level(1, 120) != 0) return -3;   /* 高电平约 80us         */

    for (i = 0; i < 5; i++)
    {
        b = 0;
        for (j = 0; j < 8; j++)
        {
            if (dht_wait_level(0, 80) != 0) return -4;   /* 低电平 50us     */

            delay_us(40);                                /* 0：26us，1：70us */
            if (GPIO_ReadInputDataBit(DHT11_PORT, DHT11_PIN) == 1)
            {
                b = (uint8_t)((b << 1) | 1);
                if (dht_wait_level(1, 60) != 0) return -5;   /* 余下的高电平 */
            }
            else
            {
                b = (uint8_t)(b << 1);
            }
        }
        buf[i] = b;
    }
    return 0;
}

int8_t dht11_read(uint8_t buf[5])
{
    int8_t rc;

    if (buf == 0) return -10;

    /* 主机起始信号：把总线拉低至少 18 ms。这里用休眠而不是忙等，
       好让系统其余部分继续运行；DHT11 对低电平更长并不介意。释放后
       传感器会在 20-40 us 之后应答，40 位的突发数据持续约 4 ms，因此
       释放动作和这次突发数据必须相对任务切换保持原子性：cloud / oled_ui
       与本任务优先级相同，只要在那 20-40 us 窗口内发生一次时间片切换，
       这次读取就会被无声地毁掉（env_ok 掉到 0 -> 湿度报警）。中断也
       一并屏蔽，所以临界区范围收得很紧。                              */
    dht_set_mode(GPIO_Mode_OUT);
    GPIO_WriteBit(DHT11_PORT, DHT11_PIN, Bit_RESET);
    vTaskDelay(pdMS_TO_TICKS(20));

    taskENTER_CRITICAL();
    GPIO_WriteBit(DHT11_PORT, DHT11_PIN, Bit_SET);
    delay_us(30);
    dht_set_mode(GPIO_Mode_IN);
    rc = dht_read_bits(buf);
    taskEXIT_CRITICAL();

    if (rc != 0) return rc;

    if ((uint8_t)(buf[0] + buf[1] + buf[2] + buf[3]) != buf[4]) return -6;

    return 0;
}

int8_t dht11_read_th(int16_t *temp_d10, uint8_t *humi_pct)
{
    uint8_t b[5];
    int8_t  rc = dht11_read(b);

    if (rc != 0) return rc;

    if (humi_pct) *humi_pct = b[0];
    if (temp_d10) *temp_d10 = (int16_t)(b[2] * 10 + b[3]);

    return 0;
}
