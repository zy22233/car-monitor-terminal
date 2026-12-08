#include "dht11.h"
#include "delay.h"
#include "FreeRTOS.h"
#include "task.h"

//dht11温湿度模块

/* 单总线时序对微秒级要求很严：40 位的突发数据是在关中断的情况下
   读取的（约 4-5 ms），每 2 s 才读一次，所以这样没问题。       */

static void dht_set_mode(GPIOMode_TypeDef mode)
{
    GPIO_InitTypeDef g;

    GPIO_StructInit(&g);
    g.GPIO_Pin   = DHT11_PIN;//pin9
    g.GPIO_Mode  = mode;
    g.GPIO_OType = GPIO_OType_PP;//推挽输出
    g.GPIO_PuPd  = GPIO_PuPd_UP;//上拉
    g.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(DHT11_PORT, &g);
}

void dht11_init(void)
{
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOG, ENABLE);

    dht_set_mode(GPIO_Mode_OUT);//输出模式
    GPIO_WriteBit(DHT11_PORT, DHT11_PIN, Bit_SET);   /* 空闲时拉高 */
}

/* 等待电平离开 'level'，超时单位为 us；0 = 在超时前已离开 */
static int8_t dht_wait_level(uint8_t level, uint16_t timeout_us)
{
    uint16_t n = 0;

    //等待DHT11_PIN 电平变化  没变则一直等待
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

    //应答前的时序流程  
    if (dht_wait_level(1, 200) != 0) return -1;   /* 响应：高 -> 低     */
    if (dht_wait_level(0, 120) != 0) return -2;   /* 低电平约 80us      */
    if (dht_wait_level(1, 120) != 0) return -3;   /* 高电平约 80us      */
    //开始应答
    //接受5个字节的数据 每个字节8位 
    for (i = 0; i < 5; i++)
    {
        b = 0;
        for (j = 0; j < 8; j++)
        {
            //0和1最开始都要等待50us
            if (dht_wait_level(0, 80) != 0) return -4;   /* 低电平 50us     */

            delay_us(40);                                /*等待26us是0，等待70us是1 */
            if (GPIO_ReadInputDataBit(DHT11_PORT, DHT11_PIN) == 1)//采集到数据为1
            {
                b = (uint8_t)((b << 1) | 1);//将采集到的数据左移1位，并加上1
                if (dht_wait_level(1, 60) != 0) return -5;   /* 等余下的高电平过完 */
            }
            else
            {
                b = (uint8_t)(b << 1);//不是1则是0，直接左移1位
            }
        }
        buf[i] = b;//将采集到的数据存入buf数组中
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
    dht_set_mode(GPIO_Mode_OUT);//设置为输出模式
    //总线拉低20ms
    GPIO_WriteBit(DHT11_PORT, DHT11_PIN, Bit_RESET);
    vTaskDelay(pdMS_TO_TICKS(20));

    taskENTER_CRITICAL();//进入临界区
    GPIO_WriteBit(DHT11_PORT, DHT11_PIN, Bit_SET);//总线拉高30ms
    delay_us(30);
    dht_set_mode(GPIO_Mode_IN);
    rc = dht_read_bits(buf);//读出数据并存入buf在返回给rc
    taskEXIT_CRITICAL();//退出临界区

    if (rc != 0) return rc;

    //前四位和等于第五位 和校验检查
    if ((uint8_t)(buf[0] + buf[1] + buf[2] + buf[3]) != buf[4]) return -6;

    return 0;
}

int8_t dht11_read_th(int16_t *temp_d10, uint8_t *humi_pct)
{
    uint8_t b[5];
    int8_t  rc = dht11_read(b);

    if (rc != 0) return rc;

    if (humi_pct) *humi_pct = b[0];//湿度
    if (temp_d10) *temp_d10 = (int16_t)(b[2] * 10 + b[3]);//温度 x10+小数位   后面用的时候在除以10

    return 0;
}
